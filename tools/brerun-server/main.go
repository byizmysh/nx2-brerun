// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"bufio"
	"context"
	"errors"
	"flag"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
)

var version = "development"

func chooseFolder() (string, error) {
	// Dialog scripts are constant. The chosen path is returned as data.
	var dialog *exec.Cmd
	switch runtime.GOOS {
	case "windows":
		dialog = exec.Command("powershell.exe", "-NoProfile", "-STA", "-Command",
			"[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); Add-Type -AssemblyName System.Windows.Forms; $d = New-Object System.Windows.Forms.FolderBrowserDialog; $d.Description = 'Choose your BreRun game library'; $d.ShowNewFolderButton = $false; if ($d.ShowDialog() -eq 'OK') { [Console]::Write($d.SelectedPath) }")
	case "darwin":
		dialog = exec.Command("osascript", "-e", `try
return POSIX path of (choose folder with prompt "Choose your BreRun game library")
on error number -128
return ""
end try`)
	case "linux":
		if os.Getenv("DISPLAY") != "" || os.Getenv("WAYLAND_DISPLAY") != "" {
			if tool, err := exec.LookPath("zenity"); err == nil {
				dialog = exec.Command(tool, "--file-selection", "--directory", "--title=Choose your BreRun game library")
			} else if tool, err := exec.LookPath("kdialog"); err == nil {
				dialog = exec.Command(tool, "--title", "Choose your BreRun game library", "--getexistingdirectory", ".")
			}
		}
	}
	if dialog != nil {
		out, err := dialog.Output()
		if err == nil {
			return strings.TrimRight(string(out), "\r\n"), nil
		}
		var exit *exec.ExitError
		if runtime.GOOS == "linux" && errors.As(err, &exit) && exit.ExitCode() == 1 {
			return "", nil
		}
	}
	fmt.Fprint(os.Stderr, "Game library folder (Enter to cancel): ")
	line, err := bufio.NewReader(os.Stdin).ReadString('\n')
	if err != nil && !errors.Is(err, io.EOF) {
		return "", err
	}
	return strings.Trim(strings.TrimSpace(line), "\""), nil
}

func run() error {
	showVersion := flag.Bool("version", false, "Print the BreRun PC Server version")
	bind := flag.String("bind", "0.0.0.0", "IPv4 interface to listen on")
	port := flag.Int("port", portDefault, "TCP and UDP port")
	flag.Usage = func() {
		fmt.Fprintln(flag.CommandLine.Output(), "BreRun PC Server\nUsage: brerun-server [--bind IP] [--port PORT] [game-library-folder]")
		flag.PrintDefaults()
	}
	flag.Parse()
	if *showVersion {
		fmt.Println("BreRun PC Server", version)
		return nil
	}
	if flag.NArg() > 1 {
		return errors.New("pass a single game library folder")
	}
	ip := net.ParseIP(*bind).To4()
	if ip == nil || !(ip.IsUnspecified() || localPeer(ip)) || *port < 0 || *port > 65535 {
		return errors.New("use a local IPv4 bind address and a port from 0 to 65535")
	}
	folder := flag.Arg(0)
	if folder == "" {
		var err error
		folder, err = chooseFolder()
		if err != nil || folder == "" {
			return err
		}
	}
	folder, err := filepath.Abs(folder)
	if err != nil {
		return err
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	return serveLibrary(ctx, folder, *bind, *port, func(addr *net.TCPAddr) {
		fmt.Printf("LISTEN %s\nBreRun PC Server %s\nSharing %s\n", addr, version, folder)
		if addr.IP.IsUnspecified() && addr.Port == portDefault {
			fmt.Println("On the console choose: Library > Sources (-) > PC server.")
		} else if addr.IP.IsLoopback() {
			fmt.Println("Loopback mode: only this computer can connect.")
		} else {
			fmt.Println("On the console highlight PC server, press Y (Server address) and enter the manual address.")
			if !addr.IP.IsUnspecified() {
				fmt.Println("Manual address:", addr)
			}
		}
		if addr.IP.IsUnspecified() {
			ifaces, _ := net.InterfaceAddrs()
			for _, a := range ifaces {
				ip, _, err := net.ParseCIDR(a.String())
				if err == nil && ip.To4() != nil && ip.IsPrivate() {
					fmt.Printf("Manual address: %s:%d\n", ip, addr.Port)
				}
			}
		}
		fmt.Println("Keep this window open while playing. Press Ctrl+C to stop.")
	})
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "BreRun PC Server:", err)
		if runtime.GOOS == "windows" && len(os.Args) == 1 {
			fmt.Fprintln(os.Stderr, "Press Enter to close.")
			bufio.NewReader(os.Stdin).ReadString('\n')
		}
		os.Exit(1)
	}
}
