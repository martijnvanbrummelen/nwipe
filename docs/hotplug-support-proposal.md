# Hotplug disk wiping

`--hotplug` starts a Linux command-line session that automatically wipes
newly inserted disks using the configured wipe method. Use it only on a
dedicated wipe station. The option implies `--autonuke`, `--nogui`, and
`--nowait`. Explicit device arguments are ignored.

```sh
nwipe --hotplug --method=prng --prng=chacha20
```

## Discovery and admission

1. Snapshot the whole block devices visible at startup and keep their
   major/minor numbers in the baseline for the lifetime of the session.
2. Poll libparted's device inventory at one-second intervals. Ignore
   partitions and leave newly discovered disks pending until a later poll.
3. Admit one pending disk at a time. Reuse nwipe's device checks, including
   `--exclude` and `--nousb`, and reject busy disks unless `--force` is set.
4. Run the selected wipe method in a worker. Keep completed or blocked
   devices in the registry until a poll observes that they are absent.

A device that reuses a startup disk's major/minor numbers is still excluded
by the baseline. On shutdown the monitor waits for the active job to return
before releasing its registry.

## Logging

Detection, admission, and wipe results use the normal nwipe log. Use
`--logfile=FILE` to append to a file. Headless output to stdout is flushed
after each log line.

## Test coverage

- `make check` covers device-path parsing, partition detection, and the
  single-job admission policy.
- The amd64 GitHub Actions job boots a Debian kernel in QEMU, waits for
  the baseline snapshot, and hot-adds a randomized 32 MiB disk image. It
  requires the explicit successful-wipe log and checks the first 4 KiB of
  the backing image for zeros after shutdown. CI uploads the guest serial
  log and QEMU diagnostics.
