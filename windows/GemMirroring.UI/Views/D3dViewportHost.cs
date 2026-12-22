using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;

namespace GemMirroring.UI.Views;

/// <summary>
/// Dedicated Win32 child HWND host for native Direct3D 11 SwapChain rendering inside WPF.
/// Keep all WPF HUD controls docked outside this host to avoid airspace clipping.
/// </summary>
public sealed class D3dViewportHost : HwndHost
{
    private nint _hwnd;

    public event Action<nint, int, int>? HandleReady;
    public event Action<int, int>? ViewportResized;
    public event Action? HandleDisposed;

    public nint ViewportHandle => _hwnd;

    protected override HandleRef BuildWindowCore(HandleRef hwndParent)
    {
        int w = Math.Max(1, (int)Math.Round(ActualWidth));
        int h = Math.Max(1, (int)Math.Round(ActualHeight));

        _hwnd = CreateWindowEx(
            0,
            "Static",
            string.Empty,
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, w, h,
            hwndParent.Handle,
            nint.Zero,
            nint.Zero,
            nint.Zero);

        HandleReady?.Invoke(_hwnd, w, h);
        return new HandleRef(this, _hwnd);
    }

    protected override void DestroyWindowCore(HandleRef hwnd)
    {
        HandleDisposed?.Invoke();
        if (hwnd.Handle != nint.Zero)
        {
            DestroyWindow(hwnd.Handle);
        }
        _hwnd = nint.Zero;
    }

    protected override void OnRenderSizeChanged(SizeChangedInfo sizeInfo)
    {
        base.OnRenderSizeChanged(sizeInfo);
        if (_hwnd != nint.Zero)
        {
            int w = Math.Max(1, (int)Math.Round(sizeInfo.NewSize.Width));
            int h = Math.Max(1, (int)Math.Round(sizeInfo.NewSize.Height));
            ViewportResized?.Invoke(w, h);
        }
    }

    private const int WS_CHILD = 0x40000000;
    private const int WS_VISIBLE = 0x10000000;
    private const int WS_CLIPSIBLINGS = 0x04000000;

    [DllImport("user32.dll", EntryPoint = "CreateWindowExW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint CreateWindowEx(
        int dwExStyle,
        string lpszClassName,
        string lpszWindowName,
        int style,
        int x, int y, int width, int height,
        nint hwndParent,
        nint hMenu,
        nint hInst,
        nint pvParam);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool DestroyWindow(nint hwnd);
}
