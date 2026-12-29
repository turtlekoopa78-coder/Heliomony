# Heliomony

Experimental Droidmony fork bringing HarmonyOS runtime support to MediaTek Helio (Mali) devices, starting with the **Redmi Note 14 4G** (Helio G99-Ultra, Mali-G57 MC2).

> **Status: Alpha / Lab Fork.** Expect crashes, black screens, OOM kills, and missing subsystems. Not a daily driver.

## Why This Fork Exists

Upstream **Droidmony** targets Snapdragon/Adreno + Mesa Turnip graphics paths. This fork explores a GPU/driver abstraction layer and low-RAM container guardrails for MediaTek Helio / ARM Mali devices.

## Hardware & Storage Reality Check

* **Target test device:** Redmi Note 14 4G (MediaTek Helio G99-Ultra, Mali-G57 MC2)
* **RAM:** 6 GB / 8 GB LPDDR4X class devices will hit heavy background-kill pressure (HyperOS / LMKD)
* **Storage:** Plan for roughly ~7 GB firmware download and ~13 GB+ free space for phone containers (do **not** bundle Huawei firmware in this repo)

## Known Limitations (Inherited / In Progress)

* Graphics/compositor support on Mali-G57 is experimental
* Calls, SMS, Bluetooth, NFC, location, and AppGallery downloads are incomplete or unsupported upstream
* Source-level GPU backend refactoring is still in progress

## Testing & Bug Reports

If you test a build on a Helio or Mali device, open an issue with:

1. **Phone model** (e.g., Redmi Note 14 4G)
2. **SoC / GPU** (e.g., Helio G99-Ultra / Mali-G57 MC2)
3. **RAM & free storage**
4. **Outcome + trimmed logs** (crash on launch, black screen, or `logcat` / tombstone lines mentioning `vulkan`, `EGL`, `mali`, or `droidmony`)

## License & Attribution

* Upstream project: **Droidmony** (`NarYuki/Droidmony`)
* License: **AGPL-3.0** — keep modifications and network-facing distributions compliant with upstream terms.
