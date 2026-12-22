using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using GemMirroring.Core.Protocol;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Storage.Streams;

namespace GemMirroring.UI;

public sealed partial class MainWindow : Window
{
    private const int ListeningPort = 49000;
    private TcpListener? _listener;
    private CancellationTokenSource? _receiverCancellation;
    private long _framesReceived;

    public MainWindow()
    {
        InitializeComponent();
        IpAddressText.Text = $"PC addresses: {GetIPv4Addresses()}\nEnter one of these addresses on your iPhone. Port: {ListeningPort}.";
        Closed += (_, _) => StopReceiver();
    }

    private void StartReceiverButton_Click(object sender, RoutedEventArgs e)
    {
        if (_listener is not null)
        {
            return;
        }

        try
        {
            _receiverCancellation = new CancellationTokenSource();
            _listener = new TcpListener(IPAddress.Any, ListeningPort);
            _listener.Start();

            StartReceiverButton.IsEnabled = false;
            StopReceiverButton.IsEnabled = true;
            StatusText.Text = $"Listening on TCP port {ListeningPort}.";
            _ = AcceptClientsAsync(_listener, _receiverCancellation.Token);
        }
        catch (Exception exception)
        {
            StopReceiver();
            StatusText.Text = $"Could not start receiver: {exception.Message}";
        }
    }

    private void StopReceiverButton_Click(object sender, RoutedEventArgs e) => StopReceiver();

    private void StopReceiver()
    {
        _receiverCancellation?.Cancel();
        _listener?.Stop();
        _listener = null;
        _receiverCancellation?.Dispose();
        _receiverCancellation = null;

        if (StartReceiverButton is not null)
        {
            StartReceiverButton.IsEnabled = true;
            StopReceiverButton.IsEnabled = false;
            StatusText.Text = "Receiver stopped.";
        }
    }

    private async Task AcceptClientsAsync(TcpListener listener, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var client = await listener.AcceptTcpClientAsync(cancellationToken);
                _ = HandleClientAsync(client, cancellationToken);
            }
        }
        catch (OperationCanceledException)
        {
            // Normal receiver shutdown.
        }
        catch (SocketException) when (cancellationToken.IsCancellationRequested)
        {
            // TcpListener.Stop() interrupts AcceptTcpClientAsync.
        }
        catch (Exception exception)
        {
            SetStatus($"Receiver error: {exception.Message}");
        }
    }

    private async Task HandleClientAsync(TcpClient client, CancellationToken cancellationToken)
    {
        using (client)
        {
            try
            {
                client.NoDelay = true;
                SetStatus($"iPhone connected from {client.Client.RemoteEndPoint}. Waiting for frames.");

                NetworkStream networkStream = client.GetStream();
                while (!cancellationToken.IsCancellationRequested)
                {
                    var headerBytes = new byte[GemmPacketHeader.ByteSize];
                    await networkStream.ReadExactlyAsync(headerBytes, cancellationToken);

                    GemmPacketHeader header = GemmPacketHeader.Decode(headerBytes);
                    if (header.PayloadLength > GemmPacketHeader.MaxMediaPayloadBytes)
                    {
                        throw new InvalidDataException($"Frame payload is too large: {header.PayloadLength} bytes.");
                    }

                    var payload = new byte[checked((int)header.PayloadLength)];
                    await networkStream.ReadExactlyAsync(payload, cancellationToken);

                    if (header.MessageType == GemmMessageType.VideoFrame)
                    {
                        await DisplayJpegFrameAsync(payload, cancellationToken);
                    }
                }
            }
            catch (OperationCanceledException)
            {
                // Normal receiver shutdown.
            }
            catch (EndOfStreamException)
            {
                SetStatus("iPhone disconnected. Receiver is ready for another connection.");
            }
            catch (IOException exception)
            {
                if (!cancellationToken.IsCancellationRequested)
                {
                    SetStatus($"iPhone stream ended: {exception.Message}");
                }
            }
            catch (Exception exception)
            {
                SetStatus($"Could not read the iPhone stream: {exception.Message}");
            }
        }
    }

    private async Task DisplayJpegFrameAsync(byte[] jpegBytes, CancellationToken cancellationToken)
    {
        var completion = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        bool queued = DispatcherQueue.TryEnqueue(async () =>
        {
            try
            {
                using var imageStream = new InMemoryRandomAccessStream();
                using (var writer = new DataWriter(imageStream))
                {
                    writer.WriteBytes(jpegBytes);
                    await writer.StoreAsync();
                    writer.DetachStream();
                }

                imageStream.Seek(0);
                var bitmap = new BitmapImage();
                await bitmap.SetSourceAsync(imageStream);
                PreviewImage.Source = bitmap;

                long frameCount = Interlocked.Increment(ref _framesReceived);
                FrameCountText.Text = $"{frameCount:N0} frames displayed.";
                StatusText.Text = "Mirroring is live.";
                completion.TrySetResult(true);
            }
            catch (Exception exception)
            {
                completion.TrySetException(exception);
            }
        });

        if (!queued)
        {
            throw new InvalidOperationException("The Windows UI dispatcher is no longer available.");
        }

        await completion.Task.WaitAsync(cancellationToken);
    }

    private void SetStatus(string message)
    {
        DispatcherQueue.TryEnqueue(() => StatusText.Text = message);
    }

    private static string GetIPv4Addresses()
    {
        var addresses = NetworkInterface.GetAllNetworkInterfaces()
            .Where(network => network.OperationalStatus == OperationalStatus.Up)
            .SelectMany(network => network.GetIPProperties().UnicastAddresses)
            .Select(address => address.Address)
            .Where(address => address.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(address))
            .Distinct()
            .Select(address => address.ToString())
            .ToArray();

        return addresses.Length == 0 ? "No active IPv4 address found." : string.Join("  |  ", addresses);
    }
}
