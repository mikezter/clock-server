// Package cli holds the bits the sim tools share: flag parsing that allows
// flags after positional arguments, and dying with a message.
package cli

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"
)

// Size is the panel's width and height in LEDs.
const Size = 16

// Parse parses args with fs and returns the positional arguments; unlike
// fs.Parse, flags may also follow them ("clock 07:45 --stream 2").
func Parse(fs *flag.FlagSet, args []string) []string {
	var pos []string
	for {
		if err := fs.Parse(args); err != nil {
			os.Exit(2)
		}
		args = fs.Args()
		if len(args) == 0 {
			return pos
		}
		pos = append(pos, args[0])
		args = args[1:]
	}
}

// Die prints "<program>: <message>" to stderr and exits with status 1.
func Die(format string, a ...any) {
	fmt.Fprintf(os.Stderr, "%s: %s\n", filepath.Base(os.Args[0]), fmt.Sprintf(format, a...))
	os.Exit(1)
}
