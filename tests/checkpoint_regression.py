"""Run the numbered development series' host regressions and retain individual logs."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
OFFLINE = """
check_direct_profile.sh layered_file_return.py layered_sd_saves.py layered_stage_errors.py
check_layered_mods.sh layered_mod_import.py layered_home_resources.py active_layered_status.py
series_direct_mod_paths.py
series_mod_stage.py series_mod_original_zip.py series_home_editions.py series_recovery_paths.py
prepared_replacement.py series_archive_inventory.py series_archive_recovery_ui.py series_nsz_space.py series_nsp_conversion.py
series_atmosphere_mods.py series_direct_crash_history.py series_direct_log_lifecycle.py series_direct_exit.py
series_direct_media.py series_direct_log_view.py series_play_tests.py series_direct_log_queue.py series_direct_log_rotation.py series_direct_log_writer.py
series_direct_log_writer_wait.py series_direct_profile_handoff.py series_direct_save_import.py
series_direct_performance.py switch1_overlay_native.py
series_direct_slots.py series_direct_graphics.py series_direct_return.py series_direct_thumbnail.py series_direct_device.py series_direct_keyboard.py device_saves.py series_direct_lifetime.py series_direct_legacy_start.py series_donor_save_identity.py series_batched_return.py series_enlarge_backup.py
series_environment.sh series_external_backend.py series_external_cache.py
series_external_image.py series_external_library_ui.py series_external_session.py
series_external_sample.sh series_external_source.sh series_external_speed.sh series_focus_handoff.py
series_footer_selection.py series_frame_present.py series_game_card.py series_game_layout.py
series_game_options.py series_library_play.py series_switch2_quick.py series_game_stack.py series_grid_navigation.py series_grid_scene.py
series_verified_duplicates.py series_launch_recheck.py series_launcher_return.py series_library_resume.py series_library_scan.py series_cover_worker.py series_folder_art.py series_library_cards.py series_app_update.py series_release_download.py series_library_pointer.py loader_root.py
series_menu_navigation.py series_mod_delete.py series_mod_lists_ui.py series_module_query.py
series_native_resource_policy.py series_native_resources.py series_navigation_timing.py
series_nso_prefix.py series_nup_orphan_cleanup.py series_nup_reader.py series_nup_retire_ui.py
series_nup_toc_layout.py series_prepare_nsp_recovery.py series_prepare_nup_bridge.py
series_prepare_nup_extract.py series_arm32_archive.py series_prepared_exefs_inventory.py series_prepared_romfs.py
series_profile_group.py series_recovery_actions.py series_recovery_process.py series_layered_settings_io.py
series_return_snapshot_store.py series_return_snapshot_ui.py series_runtime_addons.py
change_history.py donor_architecture.py series_runtime_binding.py series_runtime_lookup.py series_runtime_path_confirmation.py
series_home_save.py series_save_selector.py series_save_settings_ui.py series_save_slot_routes.py series_save_retry_scan.py series_sd_parts.py
series_setting_row_reset.py series_split_romfs.py series_switch2_language.py series_startup_account.py series_switch_update_metadata.py
series_switch_dlc.py series_switch_update_selection.py series_transfer_lifecycle.py series_transfer_xci.py series_transfer_faults.py
series_ui_labels.py series_usb_source.py series_usb_import.py switch1_donor_edition.py switch1_launch_ui.py
series_sd_parts_large.py series_sd_parts_large_ui.py series_pc_server_files.py
sd_save_runtime_report.py check_storage.sh check_save_history.sh check_install_paths.sh
series_import_save_route.py series_modfiles_reader.py series_patch_catalog.py series_patch_sources.py
series_attempt_report.py series_home_catalog.py series_orphan_return_ui.py series_shortcut_catalog.py
""".split()
NETWORK = [
    "series_mod_7z.py", "series_mod_auto_install.py", "series_mod_ftp.py",
    "series_transfer_shared.py", "series_pc_reader.py", "series_brerun_server.py",
    "series_ftp_protocol_faults.py", "series_mod_large_zip.py",
]


def run_test(name, output, arguments):
    command = ["bash" if name.endswith(".sh") else sys.executable, f"tests/{name}", *arguments]
    env = {**os.environ, "ASAN_OPTIONS": os.environ.get("ASAN_OPTIONS", "halt_on_error=1"),
           "UBSAN_OPTIONS": os.environ.get("UBSAN_OPTIONS", "halt_on_error=1")}
    log = output / f"test-{Path(name).stem}.log"
    start = time.monotonic()
    with log.open("x") as stream:
        print("Command:", command, file=stream, flush=True)
        with subprocess.Popen(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT,
                              start_new_session=True) as proc:
            try:
                code = proc.wait(timeout=600)
            except subprocess.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
                proc.wait()
                code = 124
                print("Test timed out after 600 seconds.", file=stream)
    return dict(test=f"tests/{name}", command=command, exit=code, log=log.name,
                seconds=round(time.monotonic() - start, 2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--group", choices=["offline", "network"], default="offline")
    parser.add_argument("--output", type=Path, help="New directory for this run")
    parser.add_argument("--list", action="store_true", help="List selected tests without running them")
    parser.add_argument("--host-zip", action="append", type=Path, default=[],
                        help="Official or autoloader reference ZIP for the offline host identity test")
    parser.add_argument("--pc-server", type=Path, help="Upstream net_image_server.py for PC interoperability")
    args = parser.parse_args()
    tests = list(OFFLINE if args.group == "offline" else NETWORK)
    options = {"layered_sd_saves.py": [str(ROOT / "standin/standin.nso")],
               "series_external_image.py": [str(p.resolve()) for p in args.host_zip]}
    if args.pc_server and args.group == "network":
        server = args.pc_server.resolve()
        if hashlib.sha256(server.read_bytes()).hexdigest() != "346537de463f13b57c51dd099c6d161057c4813036a92d3ade4bf996b06e0552":
            parser.error("PC reference does not match the reviewed net_image_server.py")
        tests.append("series_external_pc_interop.py")
        options["series_pc_reader.py"] = options["series_external_pc_interop.py"] = [str(server)]
    if len(set(tests)) != len(tests) or any(not (ROOT / "tests" / t).is_file() for t in tests):
        parser.error("The checkpoint suite list is incomplete or contains a duplicate")
    if args.list:
        print("\n".join(tests))
        return 0
    if not args.output:
        parser.error("--output is required when running tests")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    commit = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    version = re.search(r"^version=(.+)$", (ROOT / "build.sh").read_text(), re.M).group(1)
    results = []
    with ThreadPoolExecutor(max_workers=4 if args.group == "offline" else 1) as pool:
        jobs = [pool.submit(run_test, name, output, options.get(name, [])) for name in tests]
        for job in as_completed(jobs):
            row = job.result()
            results.append(row)
            print("PASS" if row["exit"] == 0 else "FAIL", row["test"], flush=True)
    report = dict(version=version, commit=commit.stdout.strip() if commit.returncode == 0 else None,
                  group=args.group, host_only=True, hardware_verified=False,
                  tests=sorted(results, key=lambda row: row["test"]))
    (output / "regression.json").write_text(json.dumps(report, indent=2) + "\n")
    passed = sum(row["exit"] == 0 for row in results)
    print(f"{passed}/{len(results)}")
    return int(passed != len(results))


if __name__ == "__main__":
    sys.exit(main())
