# Surface Book 2: Disk Utility

**This machine only. No CFG, USB boot, Terminal or OS update.**
Save work, check that important files are backed up elsewhere and keep
the charger connected.

1. **Shut down.** Unplug the Kingston after the screen goes off. Power
   on normally. Do not hold a volume button.
2. At the **OpenCore** boot menu press **Space** within five seconds.
   Choose **macOS Recovery** for the installed system. If prompted,
   unlock locally with the Mac login password.
3. Open **Disk Utility**. Choose **View > Show All Devices**. Expand
   the APFS container holding **Macintosh - HD** and
   **Macintosh - HD - DATA**. Identify it by these names, not a disk number.
4. Click the last volume inside that container. Click **First Aid >
   Run**, wait, then **Done**. Repeat upward for each visible volume
   and volume group in that container, then the **APFS container** itself.
   Skip a greyed-out First Aid button. **Stop at the container.**
5. Quit Disk Utility. Choose **Apple menu > Restart** and let the
   ordinary macOS entry start. Sign in on AC. Leave the Kingston out.

**Stop if you cannot identify Recovery or the target, or repair fails.**
Keep the exact error or photograph it. Do not erase, reset NVRAM, install
macOS or change partitions. Do not select the Samsung physical drive,
Windows, Ubuntu or a recovery disk image. The physical drive is shared
by three systems, so this procedure deliberately covers only the macOS
container, not the full device.

[Apple's illustrated steps](https://support.apple.com/en-us/102611) ·
[Apple instructions in Chinese](https://support.apple.com/zh-cn/102611) ·
[OpenCore auxiliary entries](https://github.com/acidanthera/OpenCorePkg/blob/master/Docs/Configuration.tex#L3192-L3207)

**After login:** report the Disk Utility result. First Aid checks the
filesystem, not the contents of Apple's Bluetooth service. The
[separate return check](references/STALLS.md#after-maintenance) is for
the maintainer.
