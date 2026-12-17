//go:build linux

package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"syscall"
	"unsafe"
)

// Linux input_event (64-bit): struct timeval (16 B) + type (2) + code (2) + value (4) = 24 B.
type inputEvent struct {
	Sec   int64
	Usec  int64
	Type  uint16
	Code  uint16
	Value int32
}

type inputID struct {
	BusType uint16
	Vendor  uint16
	Product uint16
	Version uint16
}

type inputAbsInfo struct {
	Value      int32
	Minimum    int32
	Maximum    int32
	Fuzz       int32
	Flat       int32
	Resolution int32
}

const (
	iocRead = 2
	// Sony DualShock 4 USB/Bluetooth VID/PIDs (v1 = 0x05c4, v2 = 0x09cc).
	sonyVendorID  = 0x054c
	ds4V1Product  = 0x05c4
	ds4V2Product  = 0x09cc
	ds4DongleProd = 0x0ba0
)

func ior(typ byte, nr uintptr, size uintptr) uintptr {
	return (iocRead << 30) | (size << 16) | (uintptr(typ) << 8) | nr
}

func ioctlGetID(fd uintptr) (inputID, error) {
	var id inputID
	_, _, errno := syscall.Syscall(syscall.SYS_IOCTL, fd, ior('E', 0x02, unsafe.Sizeof(id)), uintptr(unsafe.Pointer(&id)))
	if errno != 0 {
		return id, errno
	}
	return id, nil
}

func ioctlGetName(fd uintptr) (string, error) {
	var buf [256]byte
	_, _, errno := syscall.Syscall(syscall.SYS_IOCTL, fd, ior('E', 0x06, uintptr(len(buf))), uintptr(unsafe.Pointer(&buf[0])))
	if errno != 0 {
		return "", errno
	}
	if i := bytes.IndexByte(buf[:], 0); i >= 0 {
		return string(buf[:i]), nil
	}
	return string(buf[:]), nil
}

func ioctlGetAbsInfo(fd uintptr, axis uintptr) (AxisRange, error) {
	var info inputAbsInfo
	_, _, errno := syscall.Syscall(syscall.SYS_IOCTL, fd, ior('E', 0x40+axis, unsafe.Sizeof(info)), uintptr(unsafe.Pointer(&info)))
	if errno != 0 {
		return AxisRange{}, errno
	}
	return AxisRange{Min: info.Minimum, Max: info.Maximum}, nil
}

func isDS4Gamepad(id inputID, name string) bool {
	if id.Vendor != sonyVendorID {
		return false
	}
	if id.Product != ds4V1Product && id.Product != ds4V2Product && id.Product != ds4DongleProd {
		return false
	}
	lower := strings.ToLower(name)
	// DualShock 4 exposes three evdev nodes: gamepad, Motion Sensors, and Touchpad.
	if strings.Contains(lower, "motion") || strings.Contains(lower, "touchpad") {
		return false
	}
	return true
}

// findDS4 scans /dev/input/event* for a connected Sony DualShock 4 gamepad.
func findDS4(override string) (string, string, error) {
	if override != "" {
		f, err := os.Open(override)
		if err != nil {
			return "", "", err
		}
		defer f.Close()
		name, _ := ioctlGetName(f.Fd())
		return override, name, nil
	}
	matches, err := filepath.Glob("/dev/input/event*")
	if err != nil {
		return "", "", err
	}
	sort.Strings(matches)
	for _, p := range matches {
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		id, errID := ioctlGetID(f.Fd())
		name, errName := ioctlGetName(f.Fd())
		f.Close()
		if errID == nil && errName == nil && isDS4Gamepad(id, name) {
			return p, name, nil
		}
	}
	return "", "", fmt.Errorf("no DualShock 4 found")
}

func readInputEvent(r io.Reader) (inputEvent, error) {
	var ev inputEvent
	err := binary.Read(r, binary.LittleEndian, &ev)
	return ev, err
}
