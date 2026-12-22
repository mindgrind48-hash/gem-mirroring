import SwiftUI
import ReplayKit
import Network

@main
struct ScreenShareApp: App {
    var body: some Scene { WindowGroup { ContentView() } }
}

/// Finds PCs running ScreenShare Receiver (Bonjour). Also triggers the iOS Local Network permission prompt.
final class PCBrowser: ObservableObject {
    @Published var pcs: [String] = []
    private var browser: NWBrowser?
    func start() {
        let b = NWBrowser(for: .bonjour(type: "_screenshare._tcp", domain: nil), using: .tcp)
        b.browseResultsChangedHandler = { [weak self] results, _ in
            let names = results.compactMap { r -> String? in
                if case let .service(name, _, _, _) = r.endpoint { return name }
                return nil
            }
            DispatchQueue.main.async { self?.pcs = names }
        }
        b.start(queue: .main)
        browser = b
    }
}

struct BroadcastPicker: UIViewRepresentable {
    @Binding var trigger: Int
    func makeUIView(context: Context) -> RPSystemBroadcastPickerView {
        let v = RPSystemBroadcastPickerView(frame: CGRect(x: 0, y: 0, width: 1, height: 1))
        v.preferredExtension = "com.filmybro.screenshare.broadcast"
        v.showsMicrophoneButton = false
        v.alpha = 0.01
        return v
    }
    func updateUIView(_ v: RPSystemBroadcastPickerView, context: Context) {
        guard trigger > context.coordinator.last else { return }
        context.coordinator.last = trigger
        for sub in v.subviews { if let b = sub as? UIButton { b.sendActions(for: .touchUpInside) } }
    }
    func makeCoordinator() -> Coordinator { Coordinator() }
    final class Coordinator { var last = 0 }
}

struct ContentView: View {
    @StateObject private var pcBrowser = PCBrowser()
    @State private var trigger = 0
    var body: some View {
        VStack(spacing: 20) {
            Image(systemName: "rectangle.on.rectangle.angled").font(.system(size: 56)).foregroundColor(.accentColor)
            Text("ScreenShare").font(.largeTitle.bold())
            Text("Mirror this iPhone to your Windows PC over Wi-Fi/LAN.").multilineTextAlignment(.center).foregroundColor(.secondary)
            GroupBox("PCs found on this network") {
                if pcBrowser.pcs.isEmpty {
                    Text("None yet. Start ScreenShare Receiver on the PC and allow it through the Windows firewall.")
                        .font(.footnote).foregroundColor(.secondary)
                } else {
                    ForEach(pcBrowser.pcs, id: \.self) { Label($0, systemImage: "desktopcomputer") }
                }
            }
            Button { trigger += 1 } label: { Label("Start mirroring", systemImage: "play.fill").frame(maxWidth: .infinity) }
                .buttonStyle(.borderedProminent).controlSize(.large)
            Text("In the sheet that opens, choose “ScreenShare” and tap Start Broadcast. To stop, tap the red status bar or use Control Center.")
                .font(.footnote).foregroundColor(.secondary).multilineTextAlignment(.center)
            BroadcastPicker(trigger: $trigger).frame(width: 1, height: 1)
            Spacer()
        }
        .padding()
        .onAppear { pcBrowser.start() }
    }
}
