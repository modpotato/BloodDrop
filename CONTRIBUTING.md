# Contributing

Build BloodDrop on Windows x64 using the [README](README.md#build-from-source). The UI, state and tests live in `src/`. Windows integration lives in `native/`.

Keep a change focused. For a bug fix, add a regression test when practical. For a UI change, include a screenshot with no personal music or account details. Describe what you tested and any Windows version, display scaling or playback hardware involved.

Run `blood check`, `blood lint` and `blood test` before submitting. See the [guide](docs/guide.md#build-and-test) for the native checks. These tests work without a SoundCloud account.

Protect listener privacy. Use synthetic fixtures and redact personal details from screenshots and logs. Keep session files, browser profiles, HARs, keys, private links, messages and downloaded music out of commits and issue reports. If you find a security issue, use GitHub’s private vulnerability reporting option on the Security tab.

By contributing, you agree to license your contributions under the [MIT License](LICENSE).
