# Contributing

Start the bridge demo and run the checks in the README. Keep device services separate from application/provider code. Test changes with fictional accounts and temporary data directories.

For hardware changes, include the board/panel revision, firmware version, relevant sanitized serial output and what you observed. Describe battery/USB power and whether microSD was used. Never attach full flash backups, credentials or private recordings.

Keep the root MIT license and all third-party notices. Avoid adding service-specific accounts, endpoints or artwork to the default demo. New providers should have isolated tests and no mandatory external account for the starter.

Version tags currently create prereleases. Promote a release only after the hardware acceptance checks in `docs/flashing.md` have been completed for the claimed board variants.
