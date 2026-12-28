#!/usr/bin/env python3
"""Scratch: a host with the falcon and dmr mutators on and a client joining
it, on loopback, headless; each logs its items (debug.network_test_items).
    addon_game.py BINARY MAPS WORK [--client-without]"""
import os
import shutil
import signal
import subprocess
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
import test_determinism as rig  # noqa: E402

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "clmb-mutator-repo"))
SECONDS = 150


def mutators(folder, ids):
    for mutator in ids:
        shutil.copytree(os.path.join(REPO, mutator), os.path.join(folder, "data", "mutators", mutator))


def main():
    binary, maps, work = (os.path.abspath(a) for a in sys.argv[1:4])
    without = "--client-without" in sys.argv
    loadout = "--loadout" in sys.argv
    shutil.rmtree(work, ignore_errors=True)
    address = rig.loopback_address()
    host = rig.copy_environment(os.path.join(work, "host"), maps, address)
    mutators(os.path.join(work, "host"), ["falcon", "dmr"])
    variant = "slayer"
    if loadout:
        os.makedirs(os.path.join(work, "host", "saves", "gametypes"), exist_ok=True)
        with open(os.path.join(work, "host", "saves", "gametypes", "dmr.toml"), "w") as file:
            file.write('base = "slayer"\nname = "DMR"\n\n[items]\nloadout = "custom"\n'
                'primary_weapon = "addon_1"\nsecondary_weapon = "pistol"\n')
        variant = "file:dmr"
    host.update({
        "HALO_NETWORK_TEST": f"host:bloodgulch:{variant}",
        "HALO_NETWORK_TEST_START": "25",
        "HALO_SOLO_GAME": "true",
        "HALO_NETWORK_TEST_LOCAL_PLAYERS": "1",
        "HALO_TEST_INPUT": f"bot:{rig.BOT_SEED}",
        "HALO_EXIT_AFTER": str(SECONDS),
        "HALO_NO_AUDIO": "1",
        "HALO_MUTATORS": "falcon,dmr",
        "HALO_NETWORK_TEST_ITEMS": "10",
    })
    client = rig.copy_environment(os.path.join(work, "client"), maps, address)
    if not without:
        mutators(os.path.join(work, "client"), ["falcon", "dmr"])
    client.update({
        "HALO_NETWORK_TEST": "join",
        "HALO_NETWORK_TEST_ADDRESS": address,
        "HALO_NETWORK_TEST_NAME": "Keyes",
        "HALO_TEST_INPUT": f"bot:{rig.BOT_SEED + 12}",
        "HALO_EXIT_AFTER": str(SECONDS),
        "HALO_NO_AUDIO": "1",
        "HALO_NETWORK_TEST_ITEMS": "10",
    })
    processes = []
    outputs = []
    try:
        for name, env in (("host", host), ("client", client)):
            log_path = os.path.join(work, name, "out.log")
            outputs.append(open(log_path, "wb"))
            processes.append(subprocess.Popen([binary], cwd=os.path.join(work, name, "data"), env=env,
                stdout=outputs[-1], stderr=subprocess.STDOUT, start_new_session=True))
            if name == "host":
                for _ in range(60):
                    with open(log_path, "rb") as so_far:
                        if b"network test: hosting" in so_far.read():
                            break
                    time.sleep(1)
        start = time.time()
        while any(p.poll() is None for p in processes) and time.time() - start < SECONDS + 30:
            time.sleep(2)
    finally:
        for process in processes:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
        for output in outputs:
            output.close()
    for name, process in zip(("host", "client"), processes):
        print(f"{name}: exit {process.returncode}")


main()
