using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace HanLin.Tools
{
    internal sealed class StatsWindow : Window
    {
        private readonly HostActions host;
        private readonly TextBlock[] totals;
        private readonly TextBlock summary;
        private readonly TextBlock footer;
        private readonly DataGrid table;
        private readonly Button[] ranges;
        private readonly int[] days = { 7, 14, 30 };
        private TypingStats stats;
        private int range = 14;

        internal StatsWindow(HostActions host)
        {
            this.host = host;
            range = host.ReadUiPreferences().StatsDays;
            Title = "打字统计";
            Width = 700;
            Height = 610;
            WindowStyle = WindowStyle.None;
            AllowsTransparency = true;
            Background = Brushes.Transparent;
            ResizeMode = ResizeMode.NoResize;
            WindowStartupLocation = WindowStartupLocation.CenterScreen;
            FontFamily = new FontFamily(Theme.Body.FontFamily.Name);
            FontSize = 13;
            UseLayoutRounding = true;
            SnapsToDevicePixels = true;
            TextOptions.SetTextFormattingMode(this, TextFormattingMode.Display);
            TextOptions.SetTextHintingMode(this, TextHintingMode.Fixed);
            LoadPalette();

            using (var icon = System.Drawing.Icon.ExtractAssociatedIcon(System.Windows.Forms.Application.ExecutablePath))
            {
                if (icon != null)
                    Icon = Imaging.CreateBitmapSourceFromHIcon(icon.Handle, Int32Rect.Empty, BitmapSizeOptions.FromEmptyOptions());
            }
            FrameworkElement frame;
            using (var layout = typeof(StatsWindow).Assembly.GetManifestResourceStream("HanLin.Tools.StatsWindow.xaml"))
                frame = (FrameworkElement)XamlReader.Load(layout);
            var edge = (Border)frame;
            edge.Padding = new Thickness(Theme.WindowStroke);
            edge.UseLayoutRounding = false;
            edge.SnapsToDevicePixels = false;
            edge.SizeChanged += (sender, e) => DrawFrame(edge, VisualTreeHelper.GetDpi(edge));
            DpiChanged += (sender, e) => DrawFrame(edge, e.NewDpi);
            var interior = (FrameworkElement)frame.FindName("Interior");
            double radius = Theme.WindowRadius - Theme.WindowStroke;
            var clip = new RectangleGeometry { RadiusX = radius, RadiusY = radius };
            interior.Clip = clip;
            interior.SizeChanged += (sender, e) => clip.Rect = new Rect(new Point(), e.NewSize);
            RenderOptions.SetClearTypeHint(interior, ClearTypeHint.Enabled);
            Content = frame;

            ((Image)frame.FindName("Mark")).Source = Icon;
            ((UIElement)frame.FindName("Header")).MouseLeftButtonDown += (sender, e) =>
            {
                if (e.ButtonState == MouseButtonState.Pressed) DragMove();
            };
            ((Button)frame.FindName("CloseWindow")).Click += (sender, e) => Close();
            PreviewKeyDown += (sender, e) =>
            {
                if (e.Key != Key.Escape) return;
                e.Handled = true;
                Close();
            };
            totals = new[] { "Today", "Week", "Month", "Total" }.Select(name => (TextBlock)frame.FindName(name)).ToArray();
            summary = (TextBlock)frame.FindName("Summary");
            footer = (TextBlock)frame.FindName("Footer");
            table = (DataGrid)frame.FindName("Trend");
            ranges = new Button[days.Length];
            for (int i = 0; i < days.Length; i++)
            {
                int span = days[i];
                var button = (Button)frame.FindName("Range" + span);
                button.Click += (sender, e) => { range = span; RenderRange(); };
                ranges[i] = button;
            }
            ((Button)frame.FindName("Refresh")).Click += (sender, e) => Reload();
            ContentRendered += (sender, e) => ranges[Array.IndexOf(days, range)].Focus();
            Reload();
        }

        private static void DrawFrame(Border edge, DpiScale dpi)
        {
            int width = (int)Math.Round(edge.ActualWidth * dpi.DpiScaleX);
            int height = (int)Math.Round(edge.ActualHeight * dpi.DpiScaleY);
            if (width <= 0 || height <= 0) return;
            System.Drawing.Region unused;
            var pixels = ToolWindowOutline.Render(new System.Drawing.Size(width, height),
                (float)(Theme.WindowRadius * dpi.DpiScaleX), 0, Theme.WindowEdge, true, out unused);
            var image = BitmapSource.Create(width, height, dpi.PixelsPerInchX, dpi.PixelsPerInchY,
                PixelFormats.Pbgra32, null, pixels, width * 4);
            image.Freeze();
            var brush = new ImageBrush(image);
            RenderOptions.SetBitmapScalingMode(brush, BitmapScalingMode.NearestNeighbor);
            brush.Freeze();
            edge.Background = brush;
        }

        private void LoadPalette()
        {
            AddBrush("Paper", Theme.Paper);
            AddBrush("Canvas", Theme.Workspace);
            AddBrush("SecondaryPaper", Theme.SecondaryPaper);
            AddBrush("ScrollThumb", Theme.ScrollThumb);
            AddBrush("ScrollThumbHover", Theme.ScrollThumbHover);
            AddBrush("Edge", Theme.Edge);
            AddBrush("Line", Theme.Line);
            AddBrush("Ink", Theme.Ink);
            AddBrush("Muted", Theme.Muted);
            AddBrush("Accent", Theme.Accent);
            AddBrush("Alert", Theme.Alert);
            AddBrush("Tint", Theme.Tint);
            AddBrush("Hover", Theme.Hover);
            AddBrush("Pressed", Theme.Press);
            var heading = new FontFamily(Theme.Heading.FontFamily.Name);
            Resources["HeadingFont"] = heading;
            Resources["HeadingWeight"] = Theme.Heading.Bold ? FontWeights.SemiBold : FontWeights.Normal;
        }

        private void AddBrush(string key, System.Drawing.Color color)
        {
            var brush = new SolidColorBrush(Color.FromRgb(color.R, color.G, color.B));
            brush.Freeze();
            Resources[key] = brush;
        }

        private void Reload()
        {
            try { stats = host.Stats(); }
            catch (IOException) { summary.Text = "无法读取打字统计"; return; }
            catch (UnauthorizedAccessException) { summary.Text = "无法读取打字统计"; return; }
            var all = new[] { stats.Today, stats.Week, stats.Month, stats.Total };
            for (int i = 0; i < totals.Length; i++)
                totals[i].Text = all[i].ToString("N0", CultureInfo.CurrentCulture);
            summary.Text = "截至 " + DisplayDate(stats.Date);
            RenderRange();
        }

        private void RenderRange()
        {
            for (int i = 0; i < days.Length; i++)
            {
                bool selected = days[i] == range;
                ranges[i].Tag = selected ? "Selected" : null;
                AutomationProperties.SetHelpText(ranges[i], selected ? "当前时间范围" : "");
            }
            if (stats == null) return;
            var dates = Enumerable.Range(0, range).Select(offset => stats.Date.AddDays(-offset)).ToArray();
            // 统计只从第一次有记录的那天开始：更早的日期不是「那天没打字」，而是当时还没有这个功能，
            // 列出来只会是一串 0，看着像数据丢了。这里把列表起点钳到首条记录；区间内真实为 0 的日子照常显示。
            if (stats.Days.Count > 0)
            {
                DateTime first = stats.Days.Keys.First();
                dates = dates.Where(day => day >= first).ToArray();
            }
            else
            {
                dates = new DateTime[0];
            }
            var counts = dates.Select(stats.On).ToArray();
            long peak = counts.Length > 0 ? counts.Max() : 0;
            table.ItemsSource = dates.Select((date, index) => new
            {
                Date = DisplayDate(date),
                Count = counts[index],
                Fraction = peak > 0 ? counts[index] / (double)peak : 0
            }).ToArray();
            footer.Text = peak == 0 ? "这段时间暂无打字记录"
                : (dates.Length < range && dates.Length > 0
                    ? "统计自 " + DisplayDate(dates[dates.Length - 1]) + " 起 · 单日最高 "
                    : "近 " + range + " 天 · 单日最高 ")
                  + peak.ToString("N0", CultureInfo.CurrentCulture) + " 字";
        }

        private static string DisplayDate(DateTime day) { return day.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture); }
    }
}
