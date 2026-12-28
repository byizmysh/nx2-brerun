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
	case "linux", "freebsd":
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
		if (runtime.GOOS == "linux" || runtime.GOOS == "freebsd") && errors.As(err, &exit) && exit.ExitCode() == 1 {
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

func folderPreference(path string, save bool) string {
	base, err := os.UserConfigDir()
	if err != nil {
		return ""
	}
	dir := filepath.Join(base, "BreRun", "PC Link")
	file := filepath.Join(dir, "folder.txt")
	if !save {
		f, err := os.Open(file)
		if err != nil {
			return ""
		}
		defer f.Close()
		data, err := io.ReadAll(io.LimitReader(f, 32769))
		if err != nil || len(data) > 32768 {
			return ""
		}
		stored := string(data)
		if !filepath.IsAbs(stored) || filepath.Dir(stored) == stored {
			return ""
		}
		if st, e := os.Lstat(stored); e == nil && st.IsDir() {
			return stored
		}
		return ""
	}
	if filepath.Dir(path) == path {
		return ""
	}
	if err = os.MkdirAll(dir, 0700); err != nil {
		return ""
	}
	tmp, err := os.CreateTemp(dir, "folder-")
	if err != nil {
		return ""
	}
	defer os.Remove(tmp.Name())
	_, err = tmp.WriteString(path)
	if e := tmp.Close(); e != nil || err != nil {
		return ""
	}
	if os.Rename(tmp.Name(), file) != nil {
		return ""
	}
	return path
}

func printInventory(s summary) {
	fmt.Printf("Library: %d NUP, %d NSP, %d XCI, %d prepared. %d joined sets. %d notices.\n", s.NUP, s.NSP, s.XCI, s.Prepared, s.Split, s.Skipped)
	for _, msg := range s.Issues {
		fmt.Println("  ", msg)
	}
}

func run() error {
	showVersion := flag.Bool("version", false, "Print the BreRun PC Link version")
	bind := flag.String("bind", "0.0.0.0", "Local IPv4 interface")
	port := flag.Int("port", portDefault, "TCP and UDP port")
	choose := flag.Bool("choose", false, "Choose and remember a different game folder")
	check := flag.Bool("check", false, "Inspect the folder without starting the server")
	ui := flag.Bool("ui", false, "Open the local dashboard even with a folder argument")
	noUI := flag.Bool("no-ui", false, "Use the terminal only")
	flag.Usage = func() {
		fmt.Fprintln(flag.CommandLine.Output(), "BreRun PC Link\nUsage: brerun-server [options] [game-library-folder]")
		flag.PrintDefaults()
	}
	flag.Parse()
	if *showVersion {
		fmt.Println("BreRun PC Link", version)
		return nil
	}
	if flag.NArg() > 1 || (*choose && flag.NArg() > 0) || (*noUI && *ui) {
		return errors.New("choose one folder and one display mode")
	}
	ip := net.ParseIP(*bind).To4()
	if ip == nil || !(ip.IsUnspecified() || localPeer(ip)) || *port < 0 || *port > 65535 {
		return errors.New("use a local IPv4 bind address and a port from 0 to 65535")
	}
	folder := flag.Arg(0)
	desktop := folder == ""
	if desktop && !*choose {
		folder = folderPreference("", false)
	}
	selected := false
	if folder == "" {
		var err error
		folder, err = chooseFolder()
		if err != nil || folder == "" {
			return err
		}
		selected = true
	}
	folder, err := filepath.Abs(folder)
	if err != nil {
		return err
	}
	if info, err := os.Stat(folder); err != nil {
		return err
	} else if !info.IsDir() || filepath.Dir(folder) == folder {
		return errors.New("choose a dedicated games directory inside the drive")
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if *check {
		printInventory(inventory(ctx, folder))
		return nil
	}
	m := &monitor{}
	return serveLibrary(ctx, folder, *bind, *port, m, func(addr *net.TCPAddr) {
		fmt.Printf("LISTEN %s\nBreRun PC Link %s\nSharing %s\n", addr, version, folder)
		if selected && folderPreference(folder, true) == "" {
			fmt.Fprintln(os.Stderr, "Folder available for this session only.")
		}
		if addr.IP.IsLoopback() {
			fmt.Println("Loopback mode: only this computer can connect.")
		} else {
			fmt.Println("BreRun > Sources (-) > PC Link")
			if !m.discovery.Load() || !addr.IP.IsUnspecified() || addr.Port != portDefault {
				fmt.Println("Press Y on PC Link and enter the manual address.")
			}
			addresses := addresses(addr)
			if len(addresses) == 0 {
				fmt.Println("Waiting for a private LAN address. Connect this computer to the same network as the console.")
			}
			for _, a := range addresses {
				fmt.Println("Manual address:", a)
			}
		}
		fmt.Println("Read-only sharing on your private network. Leave this program running while playing.")
		fmt.Println("Ctrl+C stops PC Link. Use --choose to change folders.")
		if !*noUI && (*ui || desktop) {
			if url, e := dashboard(ctx, folder, addr, m); e != nil {
				fmt.Fprintln(os.Stderr, "Dashboard unavailable:", e)
			} else {
				fmt.Println("Local dashboard:", url)
				if runtime.GOOS == "windows" || runtime.GOOS == "darwin" || os.Getenv("DISPLAY") != "" || os.Getenv("WAYLAND_DISPLAY") != "" {
					showBrowser(url)
				}
			}
		}
		go func() {
			// Seed counters once. Console listings then update the folders they touch.
			summary := m.scan(ctx, folder)
			printInventory(summary)
		}()
	})
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "BreRun PC Link:", err)
		if runtime.GOOS == "windows" && len(os.Args) == 1 {
			fmt.Fprintln(os.Stderr, "Press Enter to close.")
			bufio.NewReader(os.Stdin).ReadString('\n')
		}
		os.Exit(1)
	}
}
