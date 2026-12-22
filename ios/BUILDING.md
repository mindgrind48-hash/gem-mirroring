# iOS build and installation notes

The CI workflow builds the iPhone app and its ReplayKit broadcast extension for the generic iOS device target, then packages an **unsigned IPA**.

The unsigned IPA is a build artifact, not an install-ready App Store package. Installing it on a physical iPhone requires signing with an Apple development/distribution certificate and a provisioning profile for the app and broadcast extension. The app bundle identifier is `com.filmybro.screenshare`.

The Windows companion is packaged separately by the Windows CI workflow. Use the complete Windows x64 ZIP so the receiver executable has its FFmpeg, USB bridge, and virtual-camera runtime dependencies beside it.
