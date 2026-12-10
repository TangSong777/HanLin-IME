using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal static class Theme
    {
        internal const int WindowStroke = 2;
        internal const int WindowRadius = 11;

        internal static bool MotionEnabled
        {
            get
            {
                return !SystemInformation.HighContrast &&
                    System.Windows.SystemParameters.ClientAreaAnimation &&
                    System.Windows.SystemParameters.UIEffects;
            }
        }

        internal static readonly Color Paper = ColorFor("#FFFCF9", SystemColors.Window);
        internal static readonly Color Workspace = ColorFor("#F4EFEA", SystemColors.Window);
        internal static readonly Color SecondaryPaper = ColorFor("#FBF6F1", SystemColors.Window);
        internal static readonly Color ScrollThumb = ColorFor("#DCCCC2", SystemColors.WindowText);
        internal static readonly Color ScrollThumbHover = ColorFor("#BA9F94", SystemColors.Highlight);
        internal static readonly Color Ink = ColorFor("#3C3C3C", SystemColors.WindowText);
        internal static readonly Color Muted = ColorFor("#736460", SystemColors.WindowText);
        internal static readonly Color Edge = ColorFor("#E2DFDD", SystemColors.WindowText);
        internal static readonly Color WindowEdge = ColorFor("#A77A72", SystemColors.WindowText);
        internal static readonly Color Line = ColorFor("#F1EFEC", SystemColors.WindowText);
        internal static readonly Color Accent = ColorFor("#E48887", SystemColors.Highlight);
        internal static readonly Color AccentInk = ColorFor("#000000", SystemColors.HighlightText);
        internal static readonly Color AccentHover = ColorFor("#D58180", SystemColors.Highlight);
        internal static readonly Color AccentPressed = ColorFor("#CC7D7C", SystemColors.Highlight);
        internal static readonly Color Tint = ColorFor("#FCEEEB", SystemColors.Window);
        internal static readonly Color Hover = ColorFor("#F9E0DE", SystemColors.Highlight);
        internal static readonly Color Press = ColorFor("#F5D1CF", SystemColors.Highlight);
        internal static readonly Color Header = ColorFor("#FAE8E6", SystemColors.Window);
        internal static readonly Color Alert = ColorFor("#93444D", SystemColors.WindowText);
        internal static readonly Font Body = new Font("Microsoft YaHei UI", 10);
        internal static readonly Font Small = new Font("Microsoft YaHei UI", 9);
        internal static readonly Font Heading = HeadingFont();
        internal static readonly Font Metric = new Font("Microsoft YaHei UI", 24, FontStyle.Bold);

        private static Color ColorFor(string hex, Color highContrast)
        {
            return SystemInformation.HighContrast ? highContrast : ColorTranslator.FromHtml(hex);
        }

        private static Font HeadingFont()
        {
            foreach (var name in new[] { "MF YueHei (Noncommercial)", "造字工房悦黑（非商用）",
                                       "MF YueHei (Noncommercial) Regular", "造字工房悦黑（非商用）常规体" })
            {
                var face = new Font(name, 13.5f);
                if (string.Equals(face.FontFamily.Name, name, StringComparison.OrdinalIgnoreCase)) return face;
                face.Dispose();
            }
            return new Font(Body.FontFamily, 13.5f, FontStyle.Bold);
        }

        internal static int Scale(int dip, int dpi) { return (int)Math.Round(dip * (double)dpi / 96); }

        internal static GraphicsPath Rounded(RectangleF border, float radius)
        {
            float diameter = Math.Min(radius * 2, Math.Min(border.Width, border.Height));
            var path = new GraphicsPath();
            if (diameter <= 0) { path.AddRectangle(border); return path; }
            path.AddArc(border.Left, border.Top, diameter, diameter, 180, 90);
            path.AddArc(border.Right - diameter, border.Top, diameter, diameter, 270, 90);
            path.AddArc(border.Right - diameter, border.Bottom - diameter, diameter, diameter, 0, 90);
            path.AddArc(border.Left, border.Bottom - diameter, diameter, diameter, 90, 90);
            path.CloseFigure();
            return path;
        }

        internal static Label Label(string text, Font font = null, Color? color = null)
        {
            return new Label {
                Text = text, Font = font ?? Body, ForeColor = color ?? Ink, BackColor = Color.Transparent,
                Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft, AutoEllipsis = true,
                Margin = Padding.Empty, UseMnemonic = false
            };
        }

        internal static TableLayoutPanel Layout(int columns, params float[] rows)
        {
            var panel = new TableLayoutPanel {
                ColumnCount = columns, RowCount = rows.Length, Dock = DockStyle.Fill,
                GrowStyle = TableLayoutPanelGrowStyle.FixedSize, Margin = Padding.Empty
            };
            for (int i = 0; i < columns; i++) panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f / columns));
            foreach (var height in rows)
                panel.RowStyles.Add(new RowStyle(height > 0 ? SizeType.Absolute : SizeType.Percent, height > 0 ? height : 100));
            return panel;
        }

        internal static InkField Field(string name) { return new InkField(name); }

        internal static DataGridView Grid()
        {
            var grid = new DataGridView {
                Dock = DockStyle.Fill, Margin = Padding.Empty, ReadOnly = true, MultiSelect = false,
                AllowUserToAddRows = false, AllowUserToDeleteRows = false, AllowUserToResizeRows = false,
                EnableHeadersVisualStyles = false, RowHeadersVisible = false, BackgroundColor = Paper,
                BorderStyle = BorderStyle.None, GridColor = Line, CellBorderStyle = DataGridViewCellBorderStyle.SingleHorizontal,
                SelectionMode = DataGridViewSelectionMode.FullRowSelect, AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill
            };
            grid.ColumnHeadersDefaultCellStyle = new DataGridViewCellStyle { BackColor = Tint, ForeColor = Ink, Font = Small };
            grid.DefaultCellStyle = new DataGridViewCellStyle {
                BackColor = Paper, ForeColor = Ink, SelectionBackColor = Tint, SelectionForeColor = Ink,
                Font = Small, Padding = new Padding(5, 0, 3, 0)
            };
            grid.AlternatingRowsDefaultCellStyle.BackColor = Paper;
            grid.RowTemplate.Height = 26;
            return grid;
        }
    }

    internal sealed class InkField : Panel
    {
        private readonly TextBox input;

        internal InkField(string name)
        {
            BackColor = Theme.Paper;
            Dock = DockStyle.Fill;
            Margin = new Padding(0, 3, 0, 4);
            input = new TextBox {
                AccessibleName = name, BorderStyle = BorderStyle.None, Font = Theme.Body,
                ForeColor = Theme.Ink, BackColor = Theme.Paper
            };
            input.TextChanged += (sender, args) => OnTextChanged(args);
            input.GotFocus += (sender, args) => Invalidate();
            input.LostFocus += (sender, args) => Invalidate();
            Controls.Add(input);
        }

        public override string Text
        {
            get { return input == null ? base.Text : input.Text; }
            set { if (input == null) base.Text = value; else input.Text = value; }
        }

        internal bool ReadOnly { set { input.ReadOnly = value; } }
        internal void MaskInput() { input.UseSystemPasswordChar = true; }

        internal void MakeReadOnlyOutput()
        {
            input.Multiline = true;
            input.ReadOnly = true;
            input.ScrollBars = ScrollBars.Vertical;
            input.Font = Theme.Small;
            PerformLayout();
        }
        internal new bool Focus() { return input.Focus(); }

        protected override void OnLayout(LayoutEventArgs e)
        {
            base.OnLayout(e);
            if (input == null) return;
            int inset = Theme.Scale(8, DeviceDpi);
            int top = input.Multiline ? inset : Math.Max(1, (Height - input.PreferredHeight) / 2);
            int height = input.Multiline ? Math.Max(1, Height - 2 * inset) : input.PreferredHeight;
            input.SetBounds(inset, top, Math.Max(1, Width - 2 * inset), height);
        }

        protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); Focus(); }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            if (Width < 2 || Height < 2) return;
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using (var frame = Theme.Rounded(new Rectangle(0, 0, Width - 1, Height - 1), Theme.Scale(5, DeviceDpi)))
            using (var stroke = new Pen(input.Focused ? Theme.Accent : Theme.Edge))
                e.Graphics.DrawPath(stroke, frame);
        }
    }

    internal sealed class InkButton : Button
    {
        private readonly bool primary;
        private readonly Action glyph;
        private bool hover;
        private bool pressed;
        private float hoverAmount;
        private float hoverStart;
        private Stopwatch hoverClock;
        private Timer hoverTimer;

        internal InkButton(string text, bool primary = false, Action glyph = Action.None)
        {
            this.primary = primary;
            this.glyph = glyph;
            Text = text;
            AccessibleName = text;
            Font = glyph == Action.None ? Theme.Body : Theme.Small;
            FlatStyle = FlatStyle.Flat;
            FlatAppearance.BorderSize = 0;
            UseVisualStyleBackColor = false;
            Dock = DockStyle.Fill;
            Margin = new Padding(3);
            Cursor = Cursors.Hand;
            DoubleBuffered = true;
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); SetHover(true); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); pressed = false; SetHover(false); }
        protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); pressed = true; Invalidate(); }
        protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); pressed = false; Invalidate(); }
        protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
        protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }

        private void SetHover(bool active)
        {
            hover = active;
            if (!Theme.MotionEnabled)
            {
                if (hoverTimer != null) hoverTimer.Stop();
                hoverAmount = active ? 1f : 0f;
                Invalidate();
                return;
            }
            hoverStart = hoverAmount;
            if (hoverTimer == null)
            {
                hoverClock = new Stopwatch();
                hoverTimer = new Timer { Interval = 16 };
                hoverTimer.Tick += AdvanceHover;
            }
            hoverClock.Restart();
            hoverTimer.Start();
            Invalidate();
        }

        private void AdvanceHover(object sender, EventArgs e)
        {
            const float durationMs = 130f;
            float progress = Math.Min(1f, hoverClock.ElapsedMilliseconds / durationMs);
            float remaining = 1f - progress;
            float target = hover ? 1f : 0f;
            hoverAmount = target + (hoverStart - target) * remaining * remaining * remaining;
            if (progress >= 1f) hoverTimer.Stop();
            Invalidate();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && hoverTimer != null) hoverTimer.Dispose();
            base.Dispose(disposing);
        }

        private static Color Blend(Color from, Color to, float amount)
        {
            return Color.FromArgb(
                (int)Math.Round(from.R + (to.R - from.R) * amount),
                (int)Math.Round(from.G + (to.G - from.G) * amount),
                (int)Math.Round(from.B + (to.B - from.B) * amount));
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var graphics = e.Graphics;
            graphics.Clear(Parent == null ? Theme.Paper : Parent.BackColor);
            graphics.SmoothingMode = SmoothingMode.AntiAlias;
            bool menu = glyph != Action.None;
            int inset = Theme.Scale(menu ? 2 : 1, DeviceDpi);
            var bounds = new Rectangle(inset, 1, Width - 1 - 2 * inset, Height - 3);
            if (bounds.Width <= 0 || bounds.Height <= 0) return;
            Color normal = Parent == null ? Theme.Paper : Parent.BackColor;
            bool highContrast = SystemInformation.HighContrast;
            float amount = highContrast ? (hover ? 1f : 0f) : hoverAmount;
            Color background = !Enabled ? normal : primary
                ? (pressed ? Theme.AccentPressed : Blend(Theme.Accent, Theme.AccentHover, amount))
                : (pressed ? Theme.Press : Blend(Selected ? Theme.Tint : normal, Theme.Hover, amount));
            Color ink = !Enabled ? Theme.Muted : primary || (highContrast && (hover || pressed))
                ? Theme.AccentInk : Theme.Ink;
            using (var path = Theme.Rounded(bounds, Theme.Scale(menu ? 5 : 7, DeviceDpi)))
            using (var fill = new SolidBrush(background))
            using (var stroke = new Pen(Focused ? Theme.Alert : Theme.Edge))
            {
                graphics.FillPath(fill, path);
                if (Focused || (!primary && !menu && Enabled)) graphics.DrawPath(stroke, path);
            }
            if (menu)
            {
                int glyphSize = Theme.Scale(14, DeviceDpi);
                DrawGlyph(graphics, new Point(bounds.X + Theme.Scale(9, DeviceDpi),
                    bounds.Y + (bounds.Height - glyphSize) / 2), glyphSize, ink);
                int label = Theme.Scale(34, DeviceDpi);
                bounds.X += label;
                bounds.Width -= label;
            }
            TextRenderer.DrawText(graphics, Text, Font, bounds, ink,
                (menu ? TextFormatFlags.Left : TextFormatFlags.HorizontalCenter) |
                TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        internal bool Selected { get; set; }

        private void DrawGlyph(Graphics graphics, Point point, int size, Color color)
        {
            var state = graphics.Save();
            graphics.TranslateTransform(point.X, point.Y);
            graphics.ScaleTransform(size / 14f, size / 14f);
            using (var pen = new Pen(color, 1.25f) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round })
            {
                if (glyph == Action.Words)
                {
                    graphics.DrawRectangle(pen, 2, 1, 10, 12);
                    graphics.DrawLine(pen, 5, 5, 9, 5);
                    graphics.DrawLine(pen, 5, 8, 9, 8);
                }
                else if (glyph == Action.Stats)
                {
                    graphics.DrawLine(pen, 2, 12, 12, 12);
                    graphics.DrawLine(pen, 4, 10, 4, 6);
                    graphics.DrawLine(pen, 7, 10, 7, 3);
                    graphics.DrawLine(pen, 10, 10, 10, 5);
                }
                else if (glyph == Action.Data)
                {
                    graphics.DrawPolygon(pen, new[] {
                        new Point(1, 11), new Point(1, 3), new Point(6, 3),
                        new Point(8, 5), new Point(13, 5), new Point(13, 11)
                    });
                }
                else if (glyph == Action.Settings)
                {
                    graphics.DrawEllipse(pen, 3, 3, 8, 8);
                    graphics.DrawEllipse(pen, 6, 6, 2, 2);
                    graphics.DrawLine(pen, 7, 1, 7, 3);
                    graphics.DrawLine(pen, 7, 11, 7, 13);
                    graphics.DrawLine(pen, 1, 7, 3, 7);
                    graphics.DrawLine(pen, 11, 7, 13, 7);
                }
            }
            graphics.Restore(state);
        }
    }

    internal enum FrameKind
    {
        Window,
        Dialog,
        Popup
    }

    internal class HanLinForm : Form
    {
        internal readonly Panel Body;
        protected readonly HoverTips Tips;
        private readonly int cornerRadius;
        private readonly FrameKind kind;

        internal HanLinForm(string caption, Size size, FrameKind kind = FrameKind.Window)
        {
            Tips = new HoverTips(this);
            this.kind = kind;
            cornerRadius = kind == FrameKind.Popup ? 8 : kind == FrameKind.Dialog ? 12 : Theme.WindowRadius;
            Text = caption;
            Font = Theme.Body;
            BackColor = Theme.Paper;
            ForeColor = Theme.Ink;
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = popup ? FormStartPosition.Manual : FormStartPosition.CenterScreen;
            ShowInTaskbar = !popup;
            TopMost = popup;
            ClientSize = size;
            Padding = new Padding(frameInset);
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            Body = new Panel { Dock = DockStyle.Fill, Padding = new Padding(popup ? 9 : 16) };
            Controls.Add(Body);
            if (!popup)
            {
                var title = new TitleStrip {
                    ColumnCount = 3, RowCount = 1, Dock = DockStyle.Top, Height = 46,
                    BackColor = Theme.Paper, Padding = new Padding(18, 0, 10, 0)
                };
                title.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 34));
                title.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
                title.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 36));
                title.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
                var mark = new PictureBox {
                    Image = Icon == null ? null : Icon.ToBitmap(), Anchor = AnchorStyles.Left,
                    Width = 26, Height = 26, SizeMode = PictureBoxSizeMode.Zoom, Margin = Padding.Empty
                };
                var label = Theme.Label(caption, Theme.Heading);
                var close = new InkButton("×") { AccessibleName = "关闭", DialogResult = DialogResult.Cancel };
                Tips.Add(close, "关闭（Esc）");
                close.Click += (sender, args) => Close();
                label.MouseDown += DragWindow;
                mark.MouseDown += DragWindow;
                title.MouseDown += DragWindow;
                title.Controls.Add(mark, 0, 0);
                title.Controls.Add(label, 1, 0);
                title.Controls.Add(close, 2, 0);
                Controls.Add(title);
            }
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && Tips != null) Tips.Dispose();
            base.Dispose(disposing);
        }

        private void DragWindow(object sender, MouseEventArgs e)
        {
            if (e.Button != MouseButtons.Left) return;
            ReleaseCapture();
            SendMessage(Handle, 0x00A1, new IntPtr(2), IntPtr.Zero);
        }

        private bool popup { get { return kind == FrameKind.Popup; } }
        private int frameInset { get { return kind == FrameKind.Window ? Theme.WindowStroke : 1; } }
        private Color frameColor
        {
            get { return kind == FrameKind.Window ? Theme.WindowEdge : kind == FrameKind.Dialog ? Theme.Line : Theme.Edge; }
        }

        protected override void OnResize(EventArgs e)
        {
            base.OnResize(e);
            UpdateClip();
        }

        protected override void OnLayout(LayoutEventArgs e)
        {
            base.OnLayout(e);
            UpdateChildClip();
        }

        protected override void OnDpiChanged(DpiChangedEventArgs e)
        {
            base.OnDpiChanged(e);
            UpdateClip();
            UpdateChildClip();
        }

        /// <summary>
        /// 无边框窗口的外框是画在 Form 上的，子控件是矩形，圆角处的弧线会被子控件盖住。
        /// 这里按内圆角把直接子控件裁成圆角形状，描边在四个角才完整（与 Notes 的 rounded_mask 同一方案）。
        /// </summary>
        private void UpdateChildClip()
        {
            if (cornerRadius <= 0 || ClientSize.Width < 8 || ClientSize.Height < 8) return;
            float scale = DeviceDpi / 96f;
            float stroke = frameInset;
            float radius = Math.Max(0f, cornerRadius * scale - stroke);
            var inner = RectangleF.Inflate(ClientRectangle, -stroke, -stroke);
            if (inner.Width <= 2 || inner.Height <= 2) return;
            using (var rounded = Theme.Rounded(inner, radius))
            {
                foreach (Control child in Controls)
                {
                    if (child == null || child.IsDisposed) continue;
                    using (var path = (GraphicsPath)rounded.Clone())
                    using (var shift = new Matrix(1f, 0f, 0f, 1f, -child.Left, -child.Top))
                    {
                        path.Transform(shift);
                        var region = new Region(path);
                        region.Intersect(new RectangleF(0f, 0f, child.Width, child.Height));
                        var old = child.Region;
                        child.Region = region;
                        if (old != null) old.Dispose();
                    }
                }
            }
        }

        private void UpdateClip()
        {
            if (cornerRadius == 0 || ClientSize.Width < 4 || ClientSize.Height < 4) return;
            using (var curve = Theme.Rounded(ClientRectangle, cornerRadius * (DeviceDpi / 96f)))
            {
                var old = Region;
                Region = new Region(curve);
                if (old != null) old.Dispose();
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            float scale = DeviceDpi / 96f;
            float stroke = frameInset * scale;
            if (ClientSize.Width <= 2 * stroke || ClientSize.Height <= 2 * stroke) return;
            float radius = cornerRadius * scale;
            var mode = e.Graphics.SmoothingMode;
            var offset = e.Graphics.PixelOffsetMode;
            // 描边不做抗锯齿：直线边本就是像素对齐的 2 DIP 实心；圆角走 AA 时 2 DIP 环在 45° 只剩约 1.5 DIP 实色，
            // 看上去比四边细。关掉 AA 后四角与四边一样是足 2 DIP 实心，也和子控件 Region 的像素裁剪边缘一致。
            e.Graphics.SmoothingMode = SmoothingMode.None;
            e.Graphics.PixelOffsetMode = PixelOffsetMode.None;
            // 两遍填充（与 Notes paintEvent 一致）：先填外圆角矩形作描边，再填内圆角矩形作纸面。
            float innerRadius = Math.Max(0f, radius - stroke);
            using (var outer = Theme.Rounded(ClientRectangle, radius))
            using (var inner = Theme.Rounded(RectangleF.Inflate(ClientRectangle, -stroke, -stroke), innerRadius))
            using (var border = new SolidBrush(frameColor))
            using (var surface = new SolidBrush(Theme.Paper))
            {
                e.Graphics.FillPath(border, outer);
                e.Graphics.FillPath(surface, inner);
            }
            e.Graphics.PixelOffsetMode = offset;
            e.Graphics.SmoothingMode = mode;
        }

        private sealed class TitleStrip : TableLayoutPanel
        {
            protected override void OnPaintBackground(PaintEventArgs e)
            {
                if (Width <= 1 || Height <= 1) return;
                using (var brush = new LinearGradientBrush(ClientRectangle, Theme.Header, Theme.Paper, 12f))
                {
                    brush.InterpolationColors = new ColorBlend {
                        Positions = new[] { 0f, .33f, 1f }, Colors = new[] { Theme.Header, Theme.Paper, Theme.Paper }
                    };
                    e.Graphics.FillRectangle(brush, ClientRectangle);
                }
                using (var pen = new Pen(Theme.Line)) e.Graphics.DrawLine(pen, 0, Height - 1, Width, Height - 1);
            }
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys keys)
        {
            if (keys != Keys.Escape) return base.ProcessCmdKey(ref msg, keys);
            Close();
            return true;
        }

        [DllImport("user32.dll")]
        private static extern bool ReleaseCapture();
        [DllImport("user32.dll")]
        private static extern IntPtr SendMessage(IntPtr window, int message, IntPtr word, IntPtr data);
    }
}
