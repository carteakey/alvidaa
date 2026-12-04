package main

import (
	"encoding/json"
	"errors"
	"flag"
	"io"
	"os"
)

func command(args []string, output io.Writer) int {
	write := func(v any) { _ = json.NewEncoder(output).Encode(v) }
	fail := func(err error) int {
		write(map[string]any{"ok": false, "runtimeStarted": false, "startupEnabled": false, "error": err.Error()})
		return 1
	}
	if len(args) == 0 {
		return fail(errors.New("explicit command required: init, inspect, inspect-package, install, select, rollback, reconcile"))
	}
	action := args[0]
	options := flag.NewFlagSet(action, flag.ContinueOnError)
	options.SetOutput(io.Discard)
	root := options.String("root", "", "explicit dedicated inert release root")
	archive := options.String("archive", "", "owned USTAR package")
	expected := options.String("expect-state", "", "exact state hash from inspect")
	pending := options.String("expect-pending", "", "exact pending hash from inspect")
	release := options.String("release", "", "installed content-addressed release")
	if e := options.Parse(args[1:]); e != nil {
		return fail(e)
	}
	if options.NArg() != 0 {
		return fail(errors.New("unexpected positional arguments"))
	}
	allowed := map[string]map[string]bool{
		"init": {"root": true}, "inspect": {"root": true}, "inspect-package": {"archive": true},
		"install": {"root": true, "archive": true, "expect-state": true}, "select": {"root": true, "release": true, "expect-state": true},
		"rollback": {"root": true, "expect-state": true}, "reconcile": {"root": true, "expect-pending": true},
	}
	flags, ok := allowed[action]
	if !ok {
		return fail(errors.New("unknown command; runtime/boot activation is not supported"))
	}
	invalid := false
	options.Visit(func(f *flag.Flag) {
		if !flags[f.Name] {
			invalid = true
		}
	})
	if invalid {
		return fail(errors.New("irrelevant command options refused"))
	}
	if action == "init" {
		if e := initialize(*root); e != nil {
			return fail(e)
		}
		write(map[string]any{"ok": true, "runtimeStarted": false, "startupEnabled": false})
		return 0
	}
	if action == "inspect-package" {
		file, e := os.Open(*archive)
		if e != nil {
			return fail(e)
		}
		defer file.Close()
		pkg, e := readPackage(file, nil)
		if e != nil {
			return fail(e)
		}
		write(map[string]any{"ok": true, "release": pkg.ID, "archiveSHA": pkg.ArchiveSHA, "manifest": pkg.Manifest, "runtimeStarted": false, "startupEnabled": false})
		return 0
	}
	s, e := openStore(*root)
	if e != nil {
		return fail(e)
	}
	defer s.close()
	if action == "inspect" {
		report, e := s.inspect()
		if e != nil {
			return fail(e)
		}
		write(report)
		return 0
	}
	var result operationResult
	switch action {
	case "install":
		result = s.install(*archive, *expected)
	case "select":
		if !hashPattern.MatchString(*release) {
			return fail(errors.New("release hash required"))
		}
		result = s.selectRelease(*release, *expected, "select")
	case "rollback":
		result = s.rollback(*expected)
	case "reconcile":
		result = s.reconcile(*pending)
	}
	write(result)
	if result.OK {
		return 0
	}
	if result.Uncertain {
		return 3
	}
	return 1
}
func main() { os.Exit(command(os.Args[1:], os.Stdout)) }
