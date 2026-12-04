package main

// Inert own-artifact packages only. No credentials/vendor libraries, app
// registration, runtime entry, default selection or startup modification.
import (
	"archive/tar"
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path"
	"regexp"
	"sort"
)

const maxArchive = 48 << 20
const maxPayload = 40 << 20
const maxManifest = 262144

type artifact struct {
	Name   string `json:"name"`
	Bytes  int64  `json:"bytes"`
	Mode   int64  `json:"mode"`
	SHA256 string `json:"sha256"`
}
type manifest struct {
	Schema                 int        `json:"schema"`
	Label                  string     `json:"label"`
	Runtime                string     `json:"runtime"`
	StartupEnabled         bool       `json:"startupEnabled"`
	DefaultLauncher        bool       `json:"defaultLauncher"`
	ProductionReady        bool       `json:"productionReady"`
	RequiresRuntimeStaging bool       `json:"requiresRuntimeStaging"`
	Files                  []artifact `json:"files"`
}
type packageInfo struct {
	Manifest       manifest
	Raw            []byte
	ID, ArchiveSHA string
}
type releaseConfig struct {
	Schema                  int  `json:"schema"`
	StartupEnabled          bool `json:"startupEnabled"`
	DefaultLauncher         bool `json:"defaultLauncher"`
	ProductionReady         bool `json:"productionReady"`
	RequiresRuntimeStaging  bool `json:"requiresRuntimeStaging"`
	ControlLeaseMaxSeconds  int  `json:"controlLeaseMaxSeconds"`
	InputLeaseMaxSeconds    int  `json:"inputLeaseMaxSeconds"`
	NativeSessionMaxSeconds int  `json:"nativeSessionMaxSeconds"`
}

var hashPattern = regexp.MustCompile(`^[a-f0-9]{64}$`)
var labelPattern = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$`)
var packPattern = regexp.MustCompile(`^pack/(?:page-[0-9]{1,3}\.rgb|wallpapers\.(?:json|txt)|wall-[a-z0-9-]{1,63}/(?:wallpaper\.rgb|catalog\.txt|glass-tint\.rgba|focus-shadow\.rgba|wallpaper\.id|apps-atlas\.rgba|top-focus\.rgba|clock-atlas\.rgba|deck-blur\.rgb|assets\.json|grid-title\.rgba|topbar\.rgba|shelf-shadow\.rgba|favorites-atlas\.rgba|grid-combined\.rgb))$`)

func digest(b []byte) string { h := sha256.Sum256(b); return hex.EncodeToString(h[:]) }
func allowedName(name string) bool {
	if name != path.Clean(name) || bytes.ContainsAny([]byte(name), "\\\x00") || name == "." || path.IsAbs(name) {
		return false
	}
	switch name {
	case "client", "input-host", "control", "guard.js", "host.html", "retained-host.html", "release-config.json", "control-LICENSE.txt":
		return true
	}
	return packPattern.MatchString(name) && !bytes.Contains([]byte(name), []byte(".."))
}
func validateManifest(m manifest) error {
	if m.Schema != 1 || !labelPattern.MatchString(m.Label) || m.Runtime != "finite-native-preview" || m.StartupEnabled || m.DefaultLauncher || m.ProductionReady || !m.RequiresRuntimeStaging || len(m.Files) < 7 || len(m.Files) > 48 {
		return errors.New("inert package policy refused")
	}
	names := map[string]bool{}
	var total int64
	for _, f := range m.Files {
		expected := int64(0444)
		if f.Name == "client" || f.Name == "input-host" || f.Name == "control" {
			expected = 0555
		}
		if !allowedName(f.Name) || names[f.Name] || f.Bytes < 1 || f.Bytes > 32<<20 || f.Mode != expected || !hashPattern.MatchString(f.SHA256) {
			return errors.New("package file declaration refused")
		}
		names[f.Name] = true
		total += f.Bytes
	}
	for _, name := range []string{"client", "input-host", "control", "guard.js", "host.html", "retained-host.html", "release-config.json", "control-LICENSE.txt", "pack/wallpapers.txt"} {
		if !names[name] {
			return errors.New("package file missing")
		}
	}
	if total > maxPayload {
		return errors.New("package payload budget exceeded")
	}
	return nil
}

// Reject duplicate JSON keys as well as unknown fields. All records are small
// bounded metadata; this parser never opens a network/credential endpoint.
func noDuplicateJSON(raw []byte) error {
	d := json.NewDecoder(bytes.NewReader(raw))
	var value func(int) error
	value = func(depth int) error {
		if depth > 12 {
			return errors.New("JSON nesting refused")
		}
		token, err := d.Token()
		if err != nil {
			return err
		}
		delim, ok := token.(json.Delim)
		if !ok {
			return nil
		}
		switch delim {
		case '{':
			keys := map[string]bool{}
			for d.More() {
				key, e := d.Token()
				if e != nil {
					return e
				}
				name, ok := key.(string)
				if !ok || keys[name] {
					return errors.New("duplicate JSON field")
				}
				keys[name] = true
				if e = value(depth + 1); e != nil {
					return e
				}
			}
		case '[':
			for d.More() {
				if e := value(depth + 1); e != nil {
					return e
				}
			}
		default:
			return errors.New("invalid JSON delimiter")
		}
		_, err = d.Token()
		return err
	}
	if err := value(0); err != nil {
		return err
	}
	if _, err := d.Token(); err != io.EOF {
		return errors.New("trailing JSON")
	}
	return nil
}
func decode(raw []byte, out any) error {
	if err := noDuplicateJSON(raw); err != nil {
		return err
	}
	d := json.NewDecoder(bytes.NewReader(raw))
	d.DisallowUnknownFields()
	if err := d.Decode(out); err != nil {
		return err
	}
	return nil
}
func fieldCount(raw []byte, count int) bool {
	var fields map[string]json.RawMessage
	if json.Unmarshal(raw, &fields) != nil || len(fields) != count {
		return false
	}
	for _, value := range fields {
		if bytes.Equal(bytes.TrimSpace(value), []byte("null")) {
			return false
		}
	}
	return true
}
func parseManifest(raw []byte) (manifest, error) {
	var m manifest
	if len(raw) > maxManifest || !fieldCount(raw, 8) {
		return m, errors.New("manifest fields/budget refused")
	}
	if err := decode(raw, &m); err != nil {
		return m, err
	}
	return m, validateManifest(m)
}
func validateConfig(raw []byte) error {
	var c releaseConfig
	if !fieldCount(raw, 8) || decode(raw, &c) != nil || c.Schema != 1 || c.StartupEnabled || c.DefaultLauncher || c.ProductionReady || !c.RequiresRuntimeStaging || c.ControlLeaseMaxSeconds != 120 || c.InputLeaseMaxSeconds != 60 || c.NativeSessionMaxSeconds != 80 {
		return errors.New("disabled release configuration refused")
	}
	return nil
}

// Walk the entire tar before staging any payload. USTAR regular files only;
// no directory/link/PAX/device entries and no nonzero bytes after tar EOF.
func readPackage(file *os.File, onFile func(artifact, io.Reader) error) (packageInfo, error) {
	var result packageInfo
	if _, err := file.Seek(0, 0); err != nil {
		return result, err
	}
	info, err := file.Stat()
	if err != nil || !info.Mode().IsRegular() || info.Size() < 1024 || info.Size() > maxArchive {
		return result, errors.New("archive metadata/budget refused")
	}
	limited := io.LimitReader(file, maxArchive+1)
	hasher := sha256.New()
	stream := io.TeeReader(limited, hasher)
	reader := tar.NewReader(stream)
	header, err := reader.Next()
	if err != nil || header.Name != "manifest.json" || header.Typeflag != tar.TypeReg || header.Format != tar.FormatUSTAR || header.Mode != 0444 || header.Size < 1 || header.Size > maxManifest || len(header.PAXRecords) != 0 || header.Linkname != "" || header.Uid != 0 || header.Gid != 0 {
		return result, errors.New("package manifest entry refused")
	}
	raw, err := io.ReadAll(io.LimitReader(reader, maxManifest+1))
	if err != nil {
		return result, err
	}
	m, err := parseManifest(raw)
	if err != nil {
		return result, err
	}
	declared := map[string]artifact{}
	for _, f := range m.Files {
		declared[f.Name] = f
	}
	seen := map[string]bool{}
	for {
		h, e := reader.Next()
		if e == io.EOF {
			break
		}
		if e != nil {
			return result, e
		}
		f, ok := declared[h.Name]
		if !ok || seen[h.Name] || h.Typeflag != tar.TypeReg || h.Format != tar.FormatUSTAR || h.Size != f.Bytes || h.Mode != f.Mode || h.Linkname != "" || h.Uid != 0 || h.Gid != 0 || len(h.PAXRecords) != 0 {
			return result, errors.New("archive entry refused")
		}
		seen[h.Name] = true
		sha := sha256.New()
		body := io.TeeReader(reader, sha)
		if f.Name == "release-config.json" {
			if f.Bytes > 16384 {
				return result, errors.New("release config budget")
			}
			config, e := io.ReadAll(body)
			if e != nil {
				return result, e
			}
			if e = validateConfig(config); e != nil {
				return result, e
			}
			if onFile != nil {
				if e = onFile(f, bytes.NewReader(config)); e != nil {
					return result, e
				}
			}
		} else {
			if onFile != nil {
				if err = onFile(f, body); err != nil {
					return result, err
				}
			}
			if _, err = io.Copy(io.Discard, body); err != nil {
				return result, err
			}
		}
		if hex.EncodeToString(sha.Sum(nil)) != f.SHA256 {
			return result, errors.New("archive content hash mismatch")
		}
	}
	if len(seen) != len(declared) {
		return result, errors.New("archive missing payload")
	}
	var trailing [4096]byte
	for {
		n, e := stream.Read(trailing[:])
		for _, b := range trailing[:n] {
			if b != 0 {
				return result, errors.New("nonzero archive trailer refused")
			}
		}
		if e == io.EOF {
			break
		}
		if e != nil {
			return result, e
		}
	}
	return packageInfo{Manifest: m, Raw: raw, ID: digest(raw), ArchiveSHA: hex.EncodeToString(hasher.Sum(nil))}, nil
}
func sortedFiles(m manifest) []artifact {
	out := append([]artifact(nil), m.Files...)
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out
}
