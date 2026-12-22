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
                Section("Windows PC") {
                    TextField("PC IPv4 address (for example 192.168.1.20)", text: $pcAddress)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.decimalPad)

                    Button {
                        UserDefaults.standard.set(pcAddress.trimmingCharacters(in: .whitespacesAndNewlines),
                                                  forKey: "GemMirroring.PCAddress")
                        session.start(host: pcAddress)
                    } label: {
                        Label("Start screen mirroring", systemImage: "airplayvideo")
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

                Section("Connection steps") {
                    Label("Connect the iPhone and PC to the same Wi-Fi network.", systemImage: "wifi")
                    Label("On Windows, start the Gem Mirroring receiver first.", systemImage: "desktopcomputer")
                    Label("Enter one of the PC IPv4 addresses shown in the Windows app.", systemImage: "number")
                    Label("Tap Start, then choose Entire Screen in Apple's sharing picker.", systemImage: "rectangle.dashed")
                }

                Section("First-release limits") {
                    Text("This is a Wi-Fi video-only preview: up to 720p at 15 FPS using JPEG frames. USB, audio, hardware H.264 encoding, recording, and virtual-camera output are not included yet.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
            .navigationTitle("Gem Mirroring")
        }
    }
}
