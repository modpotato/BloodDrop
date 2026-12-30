> [!WARNING]
> **yo, this is SUUUPER fucking experimental.** It leans on SoundCloud's web frontend, down to hardcoded Next.js chunk names for uploads, so it will likely break as soon as they push an update. PRs welcome, bla bla bla.

<p align="center">
  <img src="docs/header.svg" alt="BloodDrop" width="100%">
</p>

<h3 align="center">A native SoundCloud client for Windows, written in Blood.</h3>

<p align="center">
  <a href="https://github.com/modpotato/BloodDrop/releases/download/v0.1.1/BloodDrop-0.1.1-windows-x64.msi"><strong>Download installer</strong></a>
  · <a href="https://github.com/modpotato/BloodDrop/releases/download/v0.1.1/BloodDrop-0.1.1-windows-x64-portable.zip">Portable ZIP</a>
  · <a href="docs/guide.md">User guide</a>
  · <a href="https://github.com/modpotato/BloodDrop/releases">Releases</a>
</p>

![BloodDrop in the Blood theme showing Local files and the floating player](docs/library.png)

Open your feed, line up the next few tracks and leave a comment at the exact second the beat changes. BloodDrop keeps the player in reach while you browse. Drag tracks in the queue, or drop an MP3 or WAV from Explorer straight into your library.

**Yes, you can turn off the blood.** Press **Ctrl+,** and pick **UltraDark**. Or make your own theme with custom colors, type, layout and glass effects, then share it as JSON.

## Get started

Download the **[Windows x64 installer](https://github.com/modpotato/BloodDrop/releases/tag/v0.1.1)** and open BloodDrop from Start. It installs for your Windows user. For the portable build, extract the whole ZIP to a writable folder and run `BloodDrop.exe` there.

- **Try it first.** Search public music, or open **Local files** and drop in your own MP3 or WAV.
- **Bring your library.** Open **Settings → Accounts → Sign in with SoundCloud**. Add another account to keep libraries separate.
- **Windows requirements.** Use Windows 10 or 11 x64 with the Windows media components, the [Visual C++ x64 runtime](https://aka.ms/vs/17/release/vc_redist.x64.exe) and [WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) for sign-in. The first release is unsigned. Compare your download with `SHA256SUMS.txt` on the release page.

## Inside BloodDrop

| | |
| --- | --- |
| **Discover** | Browse Home, your feed, artists, albums and stations. Paste a SoundCloud URL into search to jump to a track or playlist. |
| **Listen** | Stream supported tracks through Windows MediaPlayer. Seek on the waveform, reorder Up next, shuffle or repeat. |
| **Collect** | Like and repost music, follow artists, build playlists and switch between list and cover views. |
| **Join in** | Pin a comment under the waveform, jump to a reply’s timestamp, share a track in a DM or check notifications. |
| **Upload** | Pick an audio file, check the account and title, then choose whether to publish it. Uploads start private. |

**Ctrl+K** searches · **Ctrl+L** opens Likes · **Ctrl+Q** opens the queue · **Ctrl+O** adds music · **Ctrl+/** shows every shortcut

The interface is drawn in Win32 and GDI+. The player runs natively. WebView2 handles sign-in and authenticated web requests. SoundCloud can change its web service, and some tracks are unavailable because of account, subscription or regional restrictions.

[Accounts and playback](docs/guide.md#connect-soundcloud) · [All shortcuts](docs/guide.md#browse-and-listen) · [Theme controls](docs/guide.md#themes) · [Privacy and local data](docs/guide.md#local-data)

## Build from source

Use [Blood 0.0.26](https://github.com/anomalyco/blood/releases/tag/v0.0.26), Clang and the Windows SDK on x64 Windows. From the repository root, run

```powershell
blood check
blood test
blood build blooddrop.main --release -o BloodDrop.exe
.\BloodDrop.exe
```

[Build the MSI and portable ZIP](packaging/README.md) · [Run the tests](docs/guide.md#build-and-test) · [Contribute](CONTRIBUTING.md)

## License

[MIT](LICENSE) © 2026 modpotato and BloodDrop contributors. See [third-party notices](docs/guide.md#assets) for bundled components.

BloodDrop is an independent project. SoundCloud does not sponsor or endorse it.
