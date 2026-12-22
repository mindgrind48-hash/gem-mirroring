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
    private TcpClient? _activeClient;
    private CancellationTokenSource? _receiverCancellation;
    private long _framesDisplayed;

    public MainWindow()
    {
        InitializeComponent();
        IpAddressText.Text =
            $"PC IPv4 addresses: {GetIPv4Addresses()}\nPort: {ListeningPort} (TCP).";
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
            var cancellation = new CancellationTokenSource();
            var listener = new TcpListener(IPAddress.Any, ListeningPort);
            listener.Start();

            _receiverCancellation = cancellation;
            _listener = listener;
            StartReceiverButton.IsEnabled = false;
            StopReceiverButton.IsEnabled = true;
            StatusText.Text = $"Listening on TCP port {ListeningPort}.";
            _ = AcceptClientsAsync(listener, cancellation);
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
        var cancellation = _receiverCancellation;
        _receiverCancellation = null;
        cancellation?.Cancel();

        _listener?.Stop();
        _listener = null;

        _activeClient?.Dispose();
        _activeClient = null;

        StartReceiverButton.IsEnabled = true;
        StopReceiverButton.IsEnabled = false;
        StatusText.Text = "Receiver stopped.";
    }

    private async Task AcceptClientsAsync(TcpListener listener, CancellationTokenSource cancellation)
    {
        CancellationToken token = cancellation.Token;
        try
        {
            while (!token.IsCancellationRequested)
            {
                TcpClient client = await listener.AcceptTcpClientAsync(token);
                client.NoDelay = true;
                _activeClient = client;
                StatusTextFromWorker($"iPhone connected from {client.Client.RemoteEndPoint}. Waiting for frames.");

                using (client)
                {
                    try
                    {
                        await ReceiveFramesAsync(client, token);
                    }
                    catch (OperationCanceledException) when (token.IsCancellationRequested)
                    {
                        break;
                    }
                    catch (EndOfStreamException)
                    {
                        StatusTextFromWorker("iPhone disconnected during a frame. Receiver is ready.");
                    }
                    catch (IOException exception)
                    {
                        if (!token.IsCancellationRequested)
                        {
                            StatusTextFromWorker($"iPhone connection ended: {exception.Message}");
                        }
                    }
                    catch (Exception exception)
                    {
                        StatusTextFromWorker($"Invalid iPhone stream: {exception.Message}");
                    }
                }

                if (ReferenceEquals(_activeClient, client))
                {
                    _activeClient = null;
                }

                if (!token.IsCancellationRequested)
                {
                    StatusTextFromWorker("Receiver is listening for an iPhone.");
                }
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            // Normal receiver shutdown.
        }
        catch (SocketException) when (token.IsCancellationRequested)
        {
            // TcpListener.Stop() interrupts AcceptTcpClientAsync.
        }
        catch (ObjectDisposedException) when (token.IsCancellationRequested)
        {
            // Normal receiver shutdown.
        }
        catch (Exception exception)
        {
            StatusTextFromWorker($"Receiver error: {exception.Message}");
        }
        finally
        {
            if (ReferenceEquals(_receiverCancellation, cancellation))
            {
                _receiverCancellation = null;
                _listener = null;
                DispatcherQueue.TryEnqueue(() =>
                {
                    StartReceiverButton.IsEnabled = true;
                    StopReceiverButton.IsEnabled = false;
                });
            }
            cancellation.Dispose();
        }
    }

    private async Task ReceiveFramesAsync(TcpClient client, CancellationToken cancellationToken)
    {
        NetworkStream networkStream = client.GetStream();

        while (!cancellationToken.IsCancellationRequested)
        {
            byte[]? jpeg = await JpegFrameProtocol.ReadAsync(networkStream, cancellationToken);
            if (jpeg is null)
            {
                return;
            }

            await DisplayJpegFrameAsync(jpeg, cancellationToken);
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

                long count = Interlocked.Increment(ref _framesDisplayed);
                FrameCountText.Text = $"{count:N0} frames displayed.";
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
            throw new InvalidOperationException("The Windows UI dispatcher is not available.");
        }

        await completion.Task.WaitAsync(cancellationToken);
    }

    private void StatusTextFromWorker(string message)
    {
        DispatcherQueue.TryEnqueue(() => StatusText.Text = message);
    }

    private static string GetIPv4Addresses()
    {
        string[] addresses = NetworkInterface.GetAllNetworkInterfaces()
            .Where(network => network.OperationalStatus == OperationalStatus.Up)
            .SelectMany(network => network.GetIPProperties().UnicastAddresses)
            .Select(address => address.Address)
            .Where(address =>
                address.AddressFamily == AddressFamily.InterNetwork
                && !IPAddress.IsLoopback(address)
                && !address.ToString().StartsWith("169.254.", StringComparison.Ordinal))
            .Distinct()
            .Select(address => address.ToString())
            .ToArray();

        return addresses.Length == 0 ? "No active IPv4 address found." : string.Join("  |  ", addresses);
    }
}
