using System.Windows;
using System.Windows.Input;

namespace GemMirroring.UI.Views;

public partial class ObsFeedWindow : Window
{
    public event Action<nint, int, int>? ViewportReady;
    public event Action<int, int>? ViewportResized;
    public event Action? ViewportDisposed;

    public ObsFeedWindow()
    {
        InitializeComponent();
        ObsViewport.HandleReady += (hwnd, w, h) => ViewportReady?.Invoke(hwnd, w, h);
        ObsViewport.ViewportResized += (w, h) => ViewportResized?.Invoke(w, h);
        ObsViewport.HandleDisposed += () => ViewportDisposed?.Invoke();
        MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState == MouseButtonState.Pressed)
            {
                DragMove();
            }
        };
        KeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape)
            {
                Close();
            }
        };
    }

    public void ApplyCanvasSize(int width, int height)
    {
        if (width > 0 && height > 0)
        {
            Width = width;
            Height = height;
        }
    }
}
