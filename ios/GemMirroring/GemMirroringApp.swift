import SwiftUI

@main
struct GemMirroringApp: App {
    var body: some Scene {
        WindowGroup {
            ScreenMirroringView()
        }
    }
}

private struct ScreenMirroringView: View {
    @StateObject private var session = ScreenMirrorSession()
    @State private var pcAddress = UserDefaults.standard.string(forKey: "GemMirroring.PCAddress") ?? ""

    var body: some View {
        NavigationStack {
            Form {
                Section("Windows receiver") {
                    TextField("PC IPv4 address", text: $pcAddress)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.decimalPad)

                    Button {
                        let address = pcAddress.trimmingCharacters(in: .whitespacesAndNewlines)
                        UserDefaults.standard.set(address, forKey: "GemMirroring.PCAddress")
                        session.start(host: address)
                    } label: {
                        Label("Connect and share screen", systemImage: "airplayvideo")
                    }
                    .disabled(pcAddress.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)

                    Button(role: .destructive) {
                        session.stop()
                    } label: {
                        Label("Stop mirroring", systemImage: "stop.circle")
                    }

                    Text(session.status)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                        .accessibilityIdentifier("mirrorStatus")
                }

                Section("How to connect") {
                    Label("Open Gem Mirroring on Windows and start its receiver.", systemImage: "desktopcomputer")
                    Label("Keep both devices on the same Wi-Fi network.", systemImage: "wifi")
                    Label("Enter the IPv4 address shown by the Windows app.", systemImage: "number")
                    Label("Tap Connect, then approve Entire Screen in Apple's system picker.", systemImage: "rectangle.dashed")
                }

                Section("Current preview limits") {
                    Text("Wi-Fi video preview only: JPEG frames, up to 1280 pixels on the longest edge and 15 FPS. Audio, USB, H.264/HEVC, recording, and virtual-camera output are not part of this first build.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
            .navigationTitle("Gem Mirroring")
        }
    }
}
