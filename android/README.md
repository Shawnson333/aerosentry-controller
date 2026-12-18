# AeroSentry for Android

Open this directory in Android Studio. Use JDK 17 as the Gradle JDK, SDK platform 35 and Build Tools 35.0.0. The wrapper uses Gradle 8.13. Use the parent checkout on android-app. See [the contract](../docs/android/CONTRACT.md) and [shared handoff](../docs/android/HANDOFF.md).

## Build and install

Run from android/ with JAVA_HOME pointing to JDK 17 and ANDROID_HOME pointing to the SDK, or configure local.properties through Android Studio.

```powershell
.\gradlew.bat testDebugUnitTest lintDebug assembleDebug
```

The default build only permits HTTPS to a private IPv4 address or a Tailscale .ts.net hostname. Prefer a private HTTPS endpoint with a trusted certificate. For the current HTTP bridge, add one quoted Gradle argument to the command above, replacing the placeholder with the bridge PC's private IPv4 address.

```powershell
.\gradlew.bat assembleDebug "-PaeroHttpHost=<private-ipv4>"
```

This generates a domain-specific exception in build output. Never commit a live address, keys, SD data or APK. The app additionally limits IPv4 to private LAN or Tailscale ranges. HTTP has no application encryption or login. Use the trusted private Tailscale connection only, restrict access to trusted devices, and never publish the bridge. Redirects and automatic HTTP retries are disabled.

The debug-signed APK is at `app/build/outputs/apk/debug/app-debug.apk`. For a chosen emulator, use `adb -s emulator-5554 install -r app/build/outputs/apk/debug/app-debug.apk` with its actual serial. On an authorized phone, transfer the APK privately and open it in Files to install. This build is for private evaluation. A distribution release needs owner-managed signing and an approved endpoint. No signing credentials are included.

## Operate

- Setup opens disconnected. Choose **Open offline demo** for synthetic status, controls and graphs. No demo command leaves the app. To use a real bridge only when authorized, connect Tailscale and enter the private URL including scheme and port (usually 8080). **Check connection** performs read-only status requests and opens Monitor. Returning to the foreground requests a new snapshot. A cold launch requires connecting again.
- The response timer measures phone contact with the bridge. Exact sensor sample ages are unavailable. Missing, invalid and stale readings are not zero. A shared reply can come from another client. Check this phone's result and current mode separately.
- Review the app's on minutes, off hours and target before Purge or either dryer start. All three may be saved by the controller even for Purge. Automatic dryer regulates From Engine RH. Neither remote dryer can arm Auto Recharge. A wet lock, saturation or Recharge start needs attention at the machine. Never try to override a refusal.
- Engine Heat uses settings stored at the unit. Armed and energized are separate. **Stop cycle** leaves Engine Heat alone and a hot Recharge performs controlled cool-down. **Heat off** stops only Engine Heat. If a stop is unconfirmed, check the machine locally. Never assume a timeout means success or failure.
- In History open **Files, import & devices**. Set a distinct device name before importing each unit’s copied daily CSV and events CSV. Files are kept in private Room storage, up to 16 MiB each. Reimport growing files to pick up completed lines. A final line without a newline is retained in the original and withheld from charts. Exact duplicate rows collapse per device. Same-time rows with different readings or event text remain distinct.
- Windows end at the newest controller timestamp. Custom dates use controller wall time, with no phone timezone conversion. Inferred cycles split at mode changes or gaps. Review clock warnings before interpreting them. Choose a signal, tap a point, pinch or use zoom and pan controls. The table follows the filters. Amber lines mark events. Switch to Events for text. Changing temperature units leaves raw exports unchanged.
- **Save CSV** and **Share CSV** under the table use all filtered rows of the selected type. The original selector in Files gives byte-for-byte snapshots. Shares use temporary read access. Deleting a device removes its library and clears temporary shares, leaving external files intact. A manual archive check is available with a live connection only. A missing index means import only. The bridge does not currently provide automatic SD retrieval.
- Local unit and Robolectric tests use fixtures and fakes only. No test needs a running bridge, board, port, or physical phone.
