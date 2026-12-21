using GemMirroring.Core.Protocol;
using Microsoft.UI.Xaml;

namespace GemMirroring.UI;
public sealed partial class MainWindow : Window
{
    public MainWindow()
    {
        InitializeComponent();
        ProtocolSummaryText.Text =
            $"Protocol: GEMM v{GemmPacketHeader.CurrentVersion} | Fixed Header: {GemmPacketHeader.ByteSize} bytes | Max Media Frame: {GemmPacketHeader.MaxMediaPayloadBytes / (1024 * 1024)} MiB";
    }
}
