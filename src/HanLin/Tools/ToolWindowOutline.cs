using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal sealed class ToolWindowOutline : NativeWindow, IDisposable
    {
        private const int Layered = 0x80000;
        private const int PassThrough = 0x20;
        private const int ToolWindow = 0x80;
        private const int NoActivate = 0x08000000;
        private const int MoveWithoutActivation = 0x0015; // SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
        private const int Samples = 8;
        private readonly int radius;
        private readonly int stroke;
        private readonly Color color;
        private Rectangle placed;
        private int paintedDpi;
        private bool ready;

        internal ToolWindowOutline(IntPtr owner, int radius, int stroke, Color color)
        {
            this.radius = radius;
            this.stroke = stroke;
            this.color = color;
            CreateHandle(new CreateParams {
                Parent = owner,
                Style = unchecked((int)0x80000000), // WS_POPUP
                ExStyle = Layered | PassThrough | ToolWindow | NoActivate
            });
        }

        internal Region Align(Rectangle bounds, int dpi)
        {
            Region surface = null;
            if (!ready || placed.Size != bounds.Size || paintedDpi != dpi)
            {
                float scale = dpi / 96f;
                var pixels = Render(bounds.Size, radius * scale, stroke * scale, color, false, out surface);
                ready = Present(pixels, bounds);
                paintedDpi = dpi;
            }
            else if (ready && placed.Location != bounds.Location)
            {
                SetWindowPos(Handle, IntPtr.Zero, bounds.X, bounds.Y, 0, 0, MoveWithoutActivation);
            }
            placed = bounds;
            if (ready && !IsWindowVisible(Handle)) ShowWindow(Handle, 4); // SW_SHOWNOACTIVATE
            if (!ready) Hide();
            return surface;
        }

        internal void Hide()
        {
            if (Handle != IntPtr.Zero && IsWindowVisible(Handle)) ShowWindow(Handle, 0);
        }

        public void Dispose() { DestroyHandle(); }

        internal static byte[] Render(Size size, float radius, float stroke, Color color, bool filled, out Region surface)
        {
            int width = size.Width, height = size.Height;
            var pixels = new byte[width * height * 4];
            radius = Math.Min(radius, Math.Min(width / 2, height / 2));
            stroke = Math.Min(radius, stroke);
            int corner = (int)Math.Ceiling(radius);
            float outerSquared = radius * radius, innerSquared = (radius - stroke) * (radius - stroke);
            surface = filled ? null : new Region(new Rectangle(0, corner, width, height - 2 * corner));
            if (filled)
            {
                for (int x = 0; x < width; ++x) WritePixel(pixels, width, x, 0, color, 255);
                int rowBytes = width * 4;
                for (int y = 1; y < height; ++y) Buffer.BlockCopy(pixels, 0, pixels, y * rowBytes, rowBytes);
            }
            for (int y = 0; y < corner; ++y)
            {
                // Reuse the same coverage at all four corners and give the normal window
                // only fully opaque pixels. The compositor blends the outer arc with the desktop.
                int firstOpaque = corner;
                for (int x = 0; x < corner; ++x)
                {
                    int outer = 0, inner = 0;
                    for (int sy = 0; sy < Samples; ++sy)
                    {
                        float py = y + (sy + .5f) / Samples;
                        float dy = Math.Max(0, radius - py);
                        for (int sx = 0; sx < Samples; ++sx)
                        {
                            float px = x + (sx + .5f) / Samples;
                            float dx = Math.Max(0, radius - px);
                            float distance = dx * dx + dy * dy;
                            if (distance > outerSquared) continue;
                            ++outer;
                            if (!filled && distance <= innerSquared && px >= stroke && py >= stroke) ++inner;
                        }
                    }
                    bool opaque = outer == Samples * Samples;
                    if (opaque) firstOpaque = Math.Min(firstOpaque, x);
                    int alpha = (int)Math.Round(255d * (opaque ? outer - inner : outer) / (Samples * Samples));
                    WritePixel(pixels, width, x, y, color, alpha);
                    WritePixel(pixels, width, width - x - 1, y, color, alpha);
                    WritePixel(pixels, width, x, height - y - 1, color, alpha);
                    WritePixel(pixels, width, width - x - 1, height - y - 1, color, alpha);
                }
                if (filled) continue;
                surface.Union(new Rectangle(firstOpaque, y, width - 2 * firstOpaque, 1));
                surface.Union(new Rectangle(firstOpaque, height - y - 1, width - 2 * firstOpaque, 1));
                int edgeAlpha = LineCoverage(stroke, y);
                for (int x = corner; edgeAlpha > 0 && x < width - corner; ++x)
                {
                    WritePixel(pixels, width, x, y, color, edgeAlpha);
                    WritePixel(pixels, width, x, height - y - 1, color, edgeAlpha);
                }
            }
            for (int x = 0; x < Math.Ceiling(stroke); ++x)
            {
                int edgeAlpha = LineCoverage(stroke, x);
                for (int y = corner; y < height - corner; ++y)
                {
                    WritePixel(pixels, width, x, y, color, edgeAlpha);
                    WritePixel(pixels, width, width - x - 1, y, color, edgeAlpha);
                }
            }
            return pixels;
        }

        private static int LineCoverage(float stroke, int pixel)
        {
            return (int)Math.Round(255 * Math.Max(0f, Math.Min(1f, stroke - pixel)));
        }

        private static void WritePixel(byte[] pixels, int width, int x, int y, Color color, int alpha)
        {
            int offset = (y * width + x) * 4;
            pixels[offset] = (byte)((color.B * alpha + 127) / 255);
            pixels[offset + 1] = (byte)((color.G * alpha + 127) / 255);
            pixels[offset + 2] = (byte)((color.R * alpha + 127) / 255);
            pixels[offset + 3] = (byte)alpha;
        }

        private bool Present(byte[] pixels, Rectangle bounds)
        {
            IntPtr dc = CreateCompatibleDC(IntPtr.Zero);
            if (dc == IntPtr.Zero) return false;
            IntPtr bitmap = IntPtr.Zero, previous = IntPtr.Zero;
            try
            {
                var header = new BitmapInfoHeader {
                    Size = 40, Width = bounds.Width, Height = -bounds.Height, Planes = 1, BitCount = 32
                };
                IntPtr buffer;
                bitmap = CreateDIBSection(dc, ref header, 0, out buffer, IntPtr.Zero, 0);
                if (bitmap == IntPtr.Zero) return false;
                Marshal.Copy(pixels, 0, buffer, pixels.Length);
                previous = SelectObject(dc, bitmap);
                if (previous == IntPtr.Zero || previous == new IntPtr(-1)) return false;
                var source = Point.Empty;
                var size = bounds.Size;
                var location = bounds.Location;
                var blend = new BlendFunction { Opacity = 255, AlphaFormat = 1 };
                return UpdateLayeredWindow(Handle, IntPtr.Zero, ref location, ref size, dc, ref source, 0, ref blend, 2);
            }
            finally
            {
                if (previous != IntPtr.Zero && previous != new IntPtr(-1)) SelectObject(dc, previous);
                if (bitmap != IntPtr.Zero) DeleteObject(bitmap);
                DeleteDC(dc);
            }
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct BlendFunction { internal byte Operation, Flags, Opacity, AlphaFormat; }

        [StructLayout(LayoutKind.Sequential)]
        private struct BitmapInfoHeader
        {
            internal uint Size;
            internal int Width, Height;
            internal ushort Planes, BitCount;
            internal uint Compression, ImageSize;
            internal int PixelsPerMeterX, PixelsPerMeterY;
            internal uint ColorsUsed, ImportantColors;
        }

        [DllImport("user32.dll")]
        private static extern bool UpdateLayeredWindow(IntPtr window, IntPtr screen, ref Point destination,
            ref Size size, IntPtr dc, ref Point source, int colorKey, ref BlendFunction blend, int flags);
        [DllImport("user32.dll")]
        private static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter, int x, int y, int cx, int cy, int flags);
        [DllImport("user32.dll")]
        private static extern bool ShowWindow(IntPtr window, int command);
        [DllImport("user32.dll")]
        private static extern bool IsWindowVisible(IntPtr window);
        [DllImport("gdi32.dll")]
        private static extern IntPtr CreateCompatibleDC(IntPtr screen);
        [DllImport("gdi32.dll")]
        private static extern IntPtr CreateDIBSection(IntPtr dc, ref BitmapInfoHeader info, uint usage,
            out IntPtr pixels, IntPtr mapping, uint offset);
        [DllImport("gdi32.dll")]
        private static extern IntPtr SelectObject(IntPtr dc, IntPtr item);
        [DllImport("gdi32.dll")]
        private static extern bool DeleteObject(IntPtr item);
        [DllImport("gdi32.dll")]
        private static extern bool DeleteDC(IntPtr dc);
    }
}
