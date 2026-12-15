# Online firmware updates (short design)

Approved in chat on 2026-12-15, on top of the installer redesign (same branch, one PR).

## Why
A firmware-only release (new MCU build or core) shouldn't need a fresh installer download. The installer checks GitHub, downloads the newer images, checks them, and uses them. A fresh installer is asked for only when the release needs new installer code.

## What happens
- Each release carries `firmware.json` plus the image files as assets. The manifest has: `format` (1), `release` (`halcyon-1.4.0`), `tag`, `min_installer`, `images` ({key: name, sha256, size} for every key in core.IMAGES and core.OPTIONAL_IMAGES; an optional image may be null), and `past_gb_cores`.
- `installer/make_firmware_manifest.py --tag vX.Y.Z` writes it from core's bundled tables. A CI job uploads it with the images as the `Project-Halcyon-firmware` artifact. The release checklist attaches them.
- The installer fetches `releases/latest/download/firmware.json` (10 s timeout, size caps).
  - **Not newer than the bundled release:** nothing changes.
  - **Newer, and `min_installer` <= this installer's version, with the same image keys:** the images whose digest differs from the bundled ones are downloaded to `~/.halcyon-installer-firmware/<release>/`. Each one is checked for size and SHA-256 and written atomically. The manifest is written last, which marks the set complete. Then the set is used: core's RELEASE, TARGET, INSTALLED, IMAGES and OPTIONAL_IMAGES are rebound, image paths point at the cache, and the bundled Game Boy cores join PAST_GB_CORES.
  - **Newer, but it needs a newer installer:** the Update tab says so and links to the release. Only the bundled or cached firmware is offered.
  - **Offline or failed:** silently, the newest complete cached set (rechecked) or the bundled firmware is used.
- A downloaded file that fails its check is deleted and never used. Images are always re-hashed before writing (core.image).
- Activation never happens while a job runs. It waits until the job finishes.

## Controls
- Settings `check_firmware` (default on). In the window it's a More menu item, "Check GitHub for new firmware". Off means bundled firmware only.
- CLI `status` and `update` follow the setting. `--online` checks even if the setting is off. `--offline` uses the bundled firmware only. `status --json` gains `firmware: {release, source}` and `needs_installer`.

## After review
- Only the MCU app and the four Halcyon cores may change online. The partition tables and the ChroMagic core (Uninstall, Restore) must match the bundled ones, or the release needs a new installer.
- Every downloaded image is checked as well as hashed. The MCU app must report the manifest's release and fit its slot. A core's bitstream must fit one FPGA slot.
- A release name the Chromatic can't show (over 32 characters) needs a new installer.
- A cached set core refuses is skipped, never fatal.
- If the latest release is no newer than the bundled one (a release was pulled), the installer goes back to the bundled firmware and empties the cache.
- The window remembers the plan it drew, and Update refuses (and redraws) if the plan has changed since.

## Not in scope
- Signing. Hashes come from the same release, so they protect against corruption, not against a compromised GitHub account. Signing can be added later.
- Prereleases. `releases/latest` skips them.
- Going back to an older release online.

## Release checklist addition
Raise `core.MIN_INSTALLER` to the new INSTALLER_VERSION when a release changes what the installer must know: a new image key, partition layout, flashing steps, FPGA version numbers, or the MCU version pattern.
