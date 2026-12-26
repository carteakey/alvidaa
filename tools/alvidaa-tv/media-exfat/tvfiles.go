// tvfiles - a tiny read-only HTTP file service for the patched Media app.
//
// The TV Media app lists USB media through the platform fsal2 volume table,
// and the platform only registers a volume for the filesystems masman can
// mount.  exFAT is not one of them on this firmware, so the stock app sees
// no device at all.
//
// Our exFAT stick is mounted by the FUSE driver at the platform own USB path
// (/mnt/usb/sda).  This service exposes that directory over loopback HTTP so
// the patched app can list it and hand the native player an URL it can fetch:
//
//	GET /list?path=<relative path>   -> JSON directory listing
//	GET /file?path=<relative path>   -> the file bytes (Range supported)
//	GET /status                      -> is the stick there, and what is it called
//	GET /health                      -> "ok"
//
// Everything is confined to the root directory; a path that escapes it
// (via .. or a symlink) is refused.
//
// The service also follows the stick: the mount is bound to a block device
// node, and the kernel hands out a different node when the stick comes
// back, so a mount that survived an eject reads nothing (EIO) and the
// player spins on it forever.  The mount is therefore made again on the
// node the kernel has now.
package main

import (
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"mime"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"time"
)

type item struct {
	Name  string `json:"name"`
	Dir   bool   `json:"dir"`
	Size  int64  `json:"size"`
	Mtime int64  `json:"mtime"`
	Type  string `json:"type"`
}

type listing struct {
	Items []item `json:"items"`
}

type statusInfo struct {
	Mounted bool   `json:"mounted"`
	Label   string `json:"label"`
}

var root string

// The mount helper that owns the mount (/var/local/alvidaa/usb-exfat.sh).
var mountScript string

// The marker that says the lane is wanted.  The mount helper writes it
// when it mounts and takes it away when it unmounts, so an explicit
// unmount stays an unmount and the service does not mount behind the
// owner's back.
const wantFile = "/var/local/alvidaa/usb-exfat.want"

// lastRemount bounds how often the mount is remade, so a mount that keeps
// failing cannot spin.
var lastRemount time.Time

// The answer to "does the mount still read", and when it was last asked.
var readAlive bool
var readChecked time.Time

// The exFAT partition the kernel currently knows about, its volume label
// and when the lookup was last made.
var exfatDev string
var exfatLabel string
var exfatChecked time.Time

// probeTTL is how long a cached blkid answer is reused.
const probeTTL = 5 * time.Second

// resolve maps a client supplied relative path to an absolute path inside
// the served root.  Symlinks are resolved before the check, so a link that
// points outside the root is refused too.
func resolve(rel string) (string, error) {
	if rel == "" {
		rel = "/"
	}
	if strings.ContainsRune(rel, 0) {
		return "", fmt.Errorf("bad path")
	}
	clean := filepath.Clean("/" + strings.TrimPrefix(rel, "/"))
	abs, err := filepath.Abs(filepath.Join(root, clean))
	if err != nil {
		return "", err
	}
	real, err := filepath.EvalSymlinks(abs)
	if err != nil {
		// A missing target is fine here; the caller reports it.
		real = abs
	}
	rootReal, err := filepath.EvalSymlinks(root)
	if err != nil {
		rootReal = root
	}
	if real != rootReal && !strings.HasPrefix(real, rootReal+string(os.PathSeparator)) {
		return "", fmt.Errorf("path escapes the served root")
	}
	return abs, nil
}

// probe answers two questions with the tool the mount script already uses:
// is there an exFAT partition, and what is it called.  blkid is the only
// thing on the TV that can see the partition behind the FUSE mount.
//
// blkid fails now and then - a device it cannot read, a busy one - and a
// failure is not an answer.  So the last answer is kept and a failed probe
// leaves it alone: reading "the stick is gone" off a failed blkid dropped
// a mount of a stick that was right there, and the platform's own USB
// toast then announced a connect and a removal every few seconds.
func probe() (string, string) {
	if time.Since(exfatChecked) < probeTTL {
		return exfatDev, exfatLabel
	}
	exfatChecked = time.Now()
	out, err := exec.Command("/bin/blkid", "-t", "TYPE=exfat", "-o", "device").Output()
	if err != nil {
		if ee, ok := err.(*exec.ExitError); ok && len(ee.Stderr) == 0 {
			// blkid ran cleanly and matched nothing: the partition is gone
			exfatDev, exfatLabel = "", ""
		}
		// anything else is not an answer: keep what we know
		return exfatDev, exfatLabel
	}
	dev := strings.TrimSpace(strings.SplitN(string(out), "\n", 2)[0])
	if dev == "" {
		exfatDev, exfatLabel = "", ""
		return "", ""
	}
	exfatDev = dev
	if l, err := exec.Command("/bin/blkid", "-s", "LABEL", "-o", "value", dev).Output(); err == nil {
		exfatLabel = strings.TrimSpace(string(l))
	}
	return exfatDev, exfatLabel
}

// mountDev returns the block device the mount at root is bound to, or ""
// if nothing is mounted there.  /proc/mounts holds the resolved path (/mnt
// is a symlink into /tmp), so the mount point is matched by its tail.
func mountDev() string {
	b, err := os.ReadFile("/proc/mounts")
	if err != nil {
		return ""
	}
	want := root
	if r, err := filepath.EvalSymlinks(root); err == nil {
		want = r
	}
	tail := "/" + filepath.Base(filepath.Dir(root)) + "/" + filepath.Base(root)
	for _, line := range strings.Split(string(b), "\n") {
		f := strings.Fields(line)
		if len(f) < 3 {
			continue
		}
		if f[1] == want || strings.HasSuffix(f[1], tail) {
			return f[0]
		}
	}
	return ""
}

// readTest opens the first file in the mount and reads a byte from it.
// A stale mount still lists its entries - the FUSE daemon has the
// metadata cached - but every read of the data fails with EIO.  The byte
// is taken well past the head of the file, so the page cache cannot
// answer for a device that is gone.
func readTest() bool {
	if mountDev() == "" {
		return false // nothing is mounted there
	}
	ents, err := os.ReadDir(root)
	if err != nil {
		return false
	}
	for _, e := range ents {
		if e.IsDir() {
			continue
		}
		f, err := os.Open(filepath.Join(root, e.Name()))
		if err != nil {
			return false
		}
		buf := make([]byte, 1)
		_, err = f.ReadAt(buf, 1<<20)
		if err == io.EOF {
			// the file is smaller than that: read its first byte instead
			_, err = f.ReadAt(buf, 0)
		}
		f.Close()
		return err == nil
	}
	return true // nothing to read
}

// readOK is readTest, cached: the app asks every three seconds.
func readOK() bool {
	if time.Since(readChecked) < probeTTL {
		return readAlive
	}
	readChecked = time.Now()
	readAlive = readTest()
	return readAlive
}

// wanted reports whether the stick is wanted: the mount helper writes
// the marker when it mounts and takes it away when it unmounts.
func wanted() bool {
	_, err := os.Stat(wantFile)
	return err == nil
}

// unmount drops the mount, lazily if it is busy (the player may still
// hold the file open).  The mount helper is not used here: its unmount
// takes the wanted marker away, and this drop is only the automatic one.
func unmount() {
	out, err := exec.Command("/bin/umount", root).CombinedOutput()
	if err != nil {
		log.Printf("umount %s: %v %s", root, err, strings.TrimSpace(string(out)))
	}
	if mountDev() == "" {
		return
	}
	out, err = exec.Command("/bin/umount", "-l", root).CombinedOutput()
	log.Printf("umount -l %s: %v %s", root, err, strings.TrimSpace(string(out)))
}

// runScript calls the mount helper, which owns the mount.
func runScript(mode string) {
	out, err := exec.Command("/bin/sh", mountScript, mode).CombinedOutput()
	if err != nil {
		log.Printf("%s %s failed: %v: %s", mountScript, mode, err,
			strings.TrimSpace(string(out)))
		return
	}
	log.Printf("%s %s: %s", mountScript, mode, strings.TrimSpace(string(out)))
}

// keepMount follows the stick.  A mount that survived an eject is bound
// to a device node that is gone (or to the old instance of the node), so
// it is dropped when the stick goes away and made again when it comes back.
//
// The mount that still reads is the truth about the stick: blkid only says
// which node to mount and what the volume is called.
func keepMount() {
	dev, _ := probe()
	mounted := mountDev()
	if mounted == "" {
		if dev != "" && wanted() {
			log.Printf("the stick is there on %s; mounting it", dev)
			runScript("mount")
			lastRemount = time.Now()
		}
		return
	}
	if readOK() {
		// the mount reads: the stick is there, whatever blkid says
		return
	}
	if dev != "" {
		// the mount is dead but the stick is there: make the mount again on
		// the node the kernel has now
		if time.Since(lastRemount) < 30*time.Second {
			return
		}
		log.Printf("the mount on %s is stale; making it again on %s", mounted, dev)
		unmount()
		runScript("mount")
		lastRemount = time.Now()
		return
	}
	// the mount is dead and there is no exFAT partition: the stick is gone
	log.Printf("the stick is gone; dropping the mount on %s", mounted)
	unmount()
}

// mountedNow reports whether the served directory is still backed by the
// stick: the mount has to be there and still read.  A drive that was
// pulled leaves the mount point behind with its entries cached, so the
// directory alone says nothing.
func mountedNow() bool {
	if _, err := os.ReadDir(root); err != nil {
		return false
	}
	return readOK()
}

func kind(name string, dir bool) string {
	if dir {
		return "dir"
	}
	switch strings.ToLower(filepath.Ext(name)) {
	case ".mp4", ".mkv", ".avi", ".ts", ".m2ts", ".mov", ".wmv", ".m4v", ".mpg",
		".mpeg", ".webm", ".3gp", ".rmvb", ".rm", ".vob", ".flv", ".mts", ".divx":
		return "video"
	case ".mp3", ".aac", ".wav", ".flac", ".ogg", ".oga", ".m4a", ".wma", ".ape", ".mid", ".midi":
		return "audio"
	case ".jpg", ".jpeg", ".png", ".bmp", ".gif", ".webp", ".heic", ".heif", ".tif", ".tiff":
		return "photo"
	case ".srt", ".sub", ".ass", ".ssa", ".lrc", ".txt", ".vtt", ".smi":
		return "text"
	}
	return "other"
}

func handleList(w http.ResponseWriter, r *http.Request) {
	rel := r.URL.Query().Get("path")
	dir, err := resolve(rel)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	entries, err := os.ReadDir(dir)
	if err != nil {
		http.Error(w, err.Error(), http.StatusNotFound)
		return
	}
	out := listing{Items: []item{}}
	for _, e := range entries {
		if strings.HasPrefix(e.Name(), ".") {
			continue
		}
		it := item{Name: e.Name(), Dir: e.IsDir()}
		if info, err := e.Info(); err == nil {
			it.Size = info.Size()
			it.Mtime = info.ModTime().Unix()
		}
		it.Type = kind(e.Name(), it.Dir)
		out.Items = append(out.Items, it)
	}
	// text/plain on purpose: the TV's XHR wraps an application/json body in
	// a JSON array, which the app then has to unwrap.
	w.Header().Set("Content-Type", "text/plain; charset=utf-8")
	w.Header().Set("Access-Control-Allow-Origin", "*")
	json.NewEncoder(w).Encode(out)
}

func handleFile(w http.ResponseWriter, r *http.Request) {
	rel := r.URL.Query().Get("path")
	path, err := resolve(rel)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	f, err := os.Open(path)
	if err != nil {
		http.Error(w, err.Error(), http.StatusNotFound)
		return
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || info.IsDir() {
		http.Error(w, "not a file", http.StatusNotFound)
		return
	}
	ct := mime.TypeByExtension(strings.ToLower(filepath.Ext(path)))
	if ct == "" {
		ct = "application/octet-stream"
	}
	w.Header().Set("Content-Type", ct)
	w.Header().Set("Accept-Ranges", "bytes")
	w.Header().Set("Access-Control-Allow-Origin", "*")
	start, end := int64(0), info.Size()-1
	status := http.StatusOK
	if rng := r.Header.Get("Range"); rng != "" {
		var s, e int64
		if strings.HasPrefix(rng, "bytes=") {
			parts := strings.SplitN(strings.TrimPrefix(rng, "bytes="), "-", 2)
			if len(parts) == 2 {
				if parts[0] != "" {
					s, _ = strconv.ParseInt(parts[0], 10, 64)
				}
				if parts[1] != "" {
					e, _ = strconv.ParseInt(parts[1], 10, 64)
				}
				if e >= info.Size() {
					e = info.Size() - 1
				}
				if s > e || s >= info.Size() {
					w.Header().Set("Content-Range", fmt.Sprintf("bytes */%d", info.Size()))
					http.Error(w, "range not satisfiable", http.StatusRequestedRangeNotSatisfiable)
					return
				}
				status = http.StatusPartialContent
				start, end = s, e
				w.Header().Set("Content-Range", fmt.Sprintf("bytes %d-%d/%d", s, e, info.Size()))
			}
		}
	}
	w.Header().Set("Content-Length", strconv.FormatInt(end-start+1, 10))
	w.WriteHeader(status)
	if r.Method == "HEAD" {
		return
	}
	if start > 0 {
		f.Seek(start, io.SeekStart)
	}
	io.CopyN(w, f, end-start+1)
}

// logRequests records what the app asked for, with the user agent it sent.
func logRequests(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		log.Printf("%s %s ua=%q origin=%q", r.Method, r.URL.RequestURI(),
			r.Header.Get("User-Agent"), r.Header.Get("Origin"))
		next.ServeHTTP(w, r)
	})
}

func main() {
	addr := flag.String("addr", "127.0.0.1:8099", "listen address")
	rootFlag := flag.String("root", "/mnt/usb/sda", "directory to serve")
	mountFlag := flag.String("mount-script", "/var/local/alvidaa/usb-exfat.sh",
		"the mount helper; the service follows the stick through it")
	flag.Parse()
	root = *rootFlag
	mountScript = *mountFlag
	// The stick is followed in the background: the mount has to be made
	// again when the stick comes back on another device node.
	go func() {
		for {
			keepMount()
			time.Sleep(5 * time.Second)
		}
	}()
	if _, err := os.Stat(root); err != nil {
		log.Printf("root %s is not there: %v", root, err)
	}
	mux := http.NewServeMux()
	mux.HandleFunc("/list", handleList)
	mux.HandleFunc("/file", handleFile)
	mux.HandleFunc("/health", func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Access-Control-Allow-Origin", "*")
		fmt.Fprintln(w, "ok")
	})
	// /status answers the two questions the patched Media app keeps asking:
	// is the stick still mounted, and what is the volume called.
	mux.HandleFunc("/status", func(w http.ResponseWriter, r *http.Request) {
		_, label := probe()
		out := statusInfo{Mounted: mountedNow(), Label: label}
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
		w.Header().Set("Access-Control-Allow-Origin", "*")
		json.NewEncoder(w).Encode(out)
	})
	srv := &http.Server{
		Addr:              *addr,
		Handler:           logRequests(mux),
		ReadHeaderTimeout: 10 * time.Second,
	}
	log.Printf("tvfiles serving %s on %s", root, *addr)
	if err := srv.ListenAndServe(); err != nil {
		log.Fatal(err)
	}
}
