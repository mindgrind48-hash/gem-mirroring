import SwiftUI
import GemMirroringProtocol

@main
struct GemMirroringApp: App {
    var body: some Scene {
        WindowGroup {
            FoundationStatusView()
        }
    }
}

/// Honest Milestone 1 entry view. Contains no simulated mirroring, camera, or connection controls.
private struct FoundationStatusView: View {
    var body: some View {
        NavigationStack {
            List {
                Section("Application") {
                    LabeledContent("Product", value: "Gem Mirroring")
                    LabeledContent("Protocol", value: "GEMM v\(GemmPacketHeader.currentVersion)")
                    LabeledContent("Header Size", value: "\(GemmPacketHeader.byteSize) bytes")
                }

                Section("Milestone 1 Status") {
                    LabeledContent("Protocol Framing", value: "Implemented")
                    LabeledContent("Screen Capture Pipeline", value: "Pending Milestone 3")
                    LabeledContent("USB / Wi-Fi Transport", value: "Pending Milestone 4")
                    LabeledContent("Phone Camera Studio", value: "Pending Milestone 7")
                }
            }
            .navigationTitle("Gem Mirroring")
        }
    }
}
