# BloodDrop user guide

BloodDrop is a Windows desktop client for SoundCloud written in Blood. Its screens, controls and floating player are drawn with Win32 and GDI+. Windows MediaPlayer handles streaming on a worker thread. Local MP3 and WAV files play through Windows MCI.

## Run

Open **BloodDrop** from Start, or extract the portable ZIP and run **BloodDrop.exe**. Keep `assets/` and `native/webview2/` beside it. Online sign-in requires the Microsoft Edge WebView2 Runtime. The player requires the Windows media components.

Home and Search work without an account. On a fresh installation the player offers a search shortcut. **Local files** accepts drag and drop. You can also add audio with **Ctrl+O**.

## Browse and listen

- **Home** includes personalized selections, recent music and discovery shelves when SoundCloud supplies them. Click the drop or the **BloodDrop** name to return Home, or click it again to scroll to the top. The sidebar shows new releases, suggested artists, likes and listening history. The insights summary uses lifetime counts for loaded public uploads.
- **Feed** shows music and reposts from people you follow. **Library** includes tracks, likes, playlists, albums, stations, following and history. Filter a collection by title or artist, switch between list and grid views, or cycle through the sorting options. Play all and Shuffle respect the current filter.
- **Search** accepts keywords, an `@handle`, or a public `https://soundcloud.com/…` profile, track or playlist URL. Press Enter to search online. Select a result for its native page. Opening a shared link leaves the current playback position alone.
- **Artist profiles** include the artist’s banner, bio, follower lists, uploads, popular tracks, albums, playlists, reposts, likes and comments. Select a name or avatar to browse further. The account menu’s **Tracks** shortcut opens your uploads.
- **Track pages** open from the player artwork or a track title. Drag the upper waveform to seek. Click beneath it to mark a comment time without moving playback. Hover a marker to read the comment. A listener’s marker or **Reply** adds their @mention to your draft. Click a comment timestamp to jump to it. Comments load in pages of 50. **Newest** and **Oldest** request the selected order from SoundCloud. Refresh reloads the first page in that order.
- Right-click a track for playback, likes, reposts, playlists, sharing and related music. **Share** can include the current position. Choosing a recipient opens an editable message. Use **Send** or Enter in the composer to send it.
- Click the player’s list icon to open the queue. Drag the grips on upcoming songs to reorder them. **Play next** moves a song immediately after the current one. Mouse Back and Forward restore the page and scroll position.

| Shortcut | Action |
| --- | --- |
| Ctrl+K | Search SoundCloud |
| Ctrl+F | Filter a collection, or open Search elsewhere |
| Ctrl+L / Ctrl+H | Likes / listening history |
| Ctrl+Q / Ctrl+O | Queue / add local music |
| Ctrl+, / Ctrl+/ | Appearance / keyboard shortcuts |
| Space | Play or pause |
| Left / Right | Seek five seconds |
| Ctrl+Left / Ctrl+Right | Previous or next track |
| Drag, then Ctrl+C | Select and copy text from descriptions, comments, bios and messages |
| Up / Down | Adjust volume |
| Esc | Dismiss an editor or menu, clear a filter, or go back |

## Connect SoundCloud

Open **Settings → Accounts**. Choose **Sign in with SoundCloud** to complete sign-in and verification inside the SoundCloud window. **Import token** accepts a single web session token for an account you control in a masked Windows field. Keep passwords, cookies and tokens private. Use **Add account** to keep profiles separate.

BloodDrop uses a separate WebView2 profile for each web account. WebView2 handles authentication, account security, informational links and authenticated requests to SoundCloud. The music pages and player run natively. Public catalog, artwork and waveform requests run in background workers.

- On login, startup or account switch, the selected profile refreshes in the background. **Refresh library** repeats the sync. **Reconnect** verifies the current account again. Paging, rate limits, session expiry and changes to the SoundCloud web service can affect results.
- Hearts on SoundCloud tracks require a connected account. The player, library and track page update after the service confirms the like or unlike. Refreshing Likes also refreshes the membership list. If SoundCloud only supplies IDs, BloodDrop can recover public track details in batches of 40. The app hides track hearts on [private tracks and your own uploads](https://help.soundcloud.com/hc/en-us/articles/115003568968-Your-Likes-Playlists). You can still react to comments on your tracks.
- Submit a comment with **Enter** or the send icon. Remove its timestamp to post an untimed comment. Replies include the recipient’s handle. Timed replies are grouped at the same point in the track. Web sign-in also enables comment hearts, artist badges and **Delete → Delete now** for your own comments. Press Esc to cancel a deletion. Failed or ambiguous submissions keep their text in memory. If a result is unknown, refresh before retrying. BloodDrop never retries an uncertain write automatically.
- Follow artists, repost tracks and public playlists, save playlists or personalized mixes, add tracks to a playlist you own, or create a new one from the track menu. New playlists and uploads start private. Private playlist titles and conversation contents stay in memory.
- Notifications and messages load when you open them. **Share** also loads recent conversation partners. The account is checked before accepting private data or making a change. Use **… → Sign out** to leave the active profile. The local music catalog remains on the device.
- Hearts on local files, queue edits, playback position and local listening history belong to the current local profile. The app also reads SoundCloud listening history when available.

### Local data

The installer writes the app to `%LOCALAPPDATA%\Programs\BloodDrop` by default. The portable app keeps its library in the extracted folder. Both save profiles, local paths, artwork, listening history and preferences in `.local` beside the executable. Uninstalling removes the app and shortcut and leaves that data in place.

Each web account has a browser data directory in `%LOCALAPPDATA%\BloodDrop\Accounts`. Treat this storage as sensitive. To remove all saved data, sign out of each account and exit BloodDrop first. Delete only the app’s own `.local` folder and the corresponding browser profiles. Browser profiles are shared across copies under the same Windows user. Back up anything you want to keep first.

### Uploads

Choose **Upload** in the sidebar. Check the account at the top, choose your own audio file and enter a title. **Upload privately** keeps the track private. Switching off **Private track** changes the button to **Publish publicly**. Choosing a file alone never sends it.

Web accounts use SoundCloud’s current upload form. BloodDrop checks the owner and storage destination before transfer, verifies the account again before publishing, then checks the returned track’s owner and visibility. If SoundCloud changes the form or rejects a request, the app shows the failure. If the result is uncertain, refresh **Your uploads** before trying again.

Open **Upload → Your uploads** to see public and private releases. Select an upload to read and post comments, mark a timestamp, react or delete your own comment. Private playback requires a processed track and a supported full-length stream on the owning account. Refresh the list after processing. The public artist page only lists public releases. Private track details, comments and playback links stay out of the saved library and session files.

### Playback and developer accounts

The public resolver requests the selected track’s current playback metadata and passes a supported, full-length HLS source to [Windows MediaPlayer](https://learn.microsoft.com/en-us/windows/apps/develop/media-playback/adaptive-streaming). Temporary grants and stream URLs remain in memory. A new selection cancels the previous request. Public playback can fail for private, preview-only, subscription-only or region-restricted music. **Settings → Playback → Offline mode** switches to local files.

If you already have a SoundCloud developer OAuth access token in `BLOODDROP_ACCESS_TOKEN`, choose **Connect developer API token** in Accounts. Only the selected, verified API profile uses it. The API path supports feed, likes, history, comments, follows, reposts, uploads where authorized and the [official streaming endpoint](https://developers.soundcloud.com/blog/api-streaming-urls/). Feed, Likes and History load on first visit and support paging. Messaging, comment reactions and deletion, and playlist changes use web sign-in. The token stays in the process environment and native request worker.

## Themes

Open **Settings → Appearance** or press **Ctrl+,**. Blood uses a dark cherry palette with a textured background and liquid edges. UltraDark restores the original charcoal palette. Custom retains your own settings while you switch modes.

In Custom, click a swatch to choose a color or click its hex value, enter six digits and press Enter. Click the font name to select an installed family. Adjust layout, glass, player size and effects with the switches and steppers. Set drip length, grain or glow to zero to disable each effect. **Use Blood** and **Use UltraDark** replace Custom with a copy of that preset. Export saves the current palette, typeface and layout as JSON. Import validates a theme and selects Custom. The waveform and frosted player switches are shared player preferences.

## Build and test

Built on Windows with Blood 0.0.26, Clang and the Windows SDK. Close running copies before replacing the executable.

```powershell
blood check
blood lint
blood test
clang -Wall -Wextra -Werror -fsyntax-only (Get-ChildItem native/*.c).FullName
blood build blooddrop.main -o BloodDrop.exe
```

Tests use synthetic metadata and a silent WAV. The MCI playback test requires an audio output device. On a host without one, use `blood test --skip-tag audio-device` to run the rest.

## Assets

The [Lucide license](../assets/lucide-LICENSE) covers the bundled icon font. The [WebView2 SDK license](../native/webview2/LICENSE.txt) covers the C header and x64 loader from Microsoft.Web.WebView2 1.0.1185.39. User-provided SoundCloud artwork and audio stay in the private local library.

The [Blood runtime](../notices/Blood-LICENSE) is MIT licensed. Its [third-party notices](../notices/Blood-NOTICES.md) include the [Unicode license](../notices/UNICODE-LICENSE.txt).
