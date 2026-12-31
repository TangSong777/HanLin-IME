using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;
using HanLin.Base;

namespace HanLin.Tools
{
    internal sealed class SettingsCard : Panel
    {
        internal readonly int LayoutHeight;

        internal SettingsCard(string title, int contentHeight, Control content)
        {
            Dock = DockStyle.Fill;
            BackColor = Theme.Workspace;
            AccessibleName = title;
            AccessibleRole = AccessibleRole.Grouping;
            Padding = new Padding(Metrics.SpaceCard, Metrics.SpaceRow, Metrics.SpaceCard, Metrics.SpaceMd);
            Height = LayoutHeight = contentHeight + 26 + Padding.Vertical;
            SetStyle(ControlStyles.ResizeRedraw | ControlStyles.OptimizedDoubleBuffer, true);
            var layout = Theme.Layout(1, 26, 0);
            layout.BackColor = Theme.Paper;
            layout.Controls.Add(Theme.Label(title, Theme.Section), 0, 0);
            layout.Controls.Add(content, 0, 1);
            Controls.Add(layout);
        }

        protected override void OnPaintBackground(PaintEventArgs e)
        {
            base.OnPaintBackground(e);
            if (Width < 2 || Height < 2) return;
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using (var path = Theme.Rounded(new RectangleF(.5f, .5f, Width - 1f, Height - 1f), Theme.Scale(Metrics.RadiusCard, DeviceDpi)))
            using (var fill = new SolidBrush(Theme.Paper))
            using (var edge = new Pen(Theme.Edge))
            {
                e.Graphics.FillPath(fill, path);
                e.Graphics.DrawPath(edge, path);
            }
        }
    }

    internal sealed class SettingsCheck : CheckBox
    {
        private bool hover;

        internal SettingsCheck(string label, bool value)
        {
            Text = AccessibleName = label;
            Checked = value;
            Dock = DockStyle.Fill;
            Margin = Padding.Empty;
            Font = Theme.Body;
            FlatStyle = FlatStyle.Flat;
            Cursor = Cursors.Hand;
            SetStyle(ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer, true);
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = false; Invalidate(); }
        protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
        protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }
        protected override void OnCheckedChanged(EventArgs e) { base.OnCheckedChanged(e); Invalidate(); }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.Clear(Theme.Paper);
            if (Width < 2 || Height < 2) return;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            var row = new RectangleF(.5f, 1.5f, Width - 1, Math.Max(1, Height - 3));
            using (var path = Theme.Rounded(row, Theme.Scale(Metrics.RadiusField, DeviceDpi)))
            using (var background = new SolidBrush(Theme.Tint))
            using (var focus = new Pen(Theme.Alert, Theme.Scale(Metrics.SizeFocus, DeviceDpi)) { Alignment = PenAlignment.Inset })
            {
                if (Enabled && hover) g.FillPath(background, path);
                if (Focused) g.DrawPath(focus, path);
            }
            int size = Theme.Scale(Metrics.SizeCheck, DeviceDpi);
            int x = Theme.Scale(7, DeviceDpi), y = (Height - size) / 2;
            Color checkColor = Enabled ? Theme.Accent : Theme.Muted;
            using (var box = Theme.Rounded(new Rectangle(x, y, size, size), Theme.Scale(Metrics.RadiusCheck, DeviceDpi)))
            using (var fill = new SolidBrush(Checked ? checkColor : Theme.Paper))
            using (var edge = new Pen(Checked ? checkColor : Theme.Muted))
            {
                g.FillPath(fill, box);
                g.DrawPath(edge, box);
            }
            if (Checked)
            {
                using (var mark = new Pen(Enabled ? Theme.AccentInk : Theme.Paper, Theme.Scale(2, DeviceDpi)) {
                    StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round
                }) g.DrawLines(mark, new[] { new PointF(x + size * .24f, y + size * .52f),
                    new PointF(x + size * .43f, y + size * .7f), new PointF(x + size * .77f, y + size * .32f) });
            }
            int left = x + size + Theme.Scale(Metrics.SpaceSm, DeviceDpi);
            TextRenderer.DrawText(g, Text, Font, new Rectangle(left, 0, Math.Max(0, Width - left), Height), Enabled ? Theme.Ink : Theme.Muted,
                TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }
    }

    internal sealed class SettingsViewport : Panel
    {
        private readonly Panel clip = new Panel();
        private readonly Control content;
        private readonly ScrollRail rail;
        private readonly bool fitContentHeight;
        private int offset;
        private int wheelRemainder;
        private bool watchingFocus;

        internal SettingsViewport(Control content, bool fitContentHeight = false, string railName = "设置页滚动条")
        {
            this.content = content;
            this.fitContentHeight = fitContentHeight;
            Dock = DockStyle.Fill;
            clip.TabIndex = 0;
            content.Dock = DockStyle.None;
            clip.Controls.Add(content);
            rail = new ScrollRail(this) { AccessibleName = railName, TabIndex = 1, Visible = false };
            Controls.Add(clip);
            Controls.Add(rail);
        }

        private int MaximumOffset { get { return Math.Max(0, content.Height - ClientSize.Height); } }

        protected override void OnLayout(LayoutEventArgs e)
        {
            base.OnLayout(e);
            if (rail == null) return;
            if (fitContentHeight)
                content.Height = content.GetPreferredSize(new Size(Math.Max(1, ClientSize.Width), 0)).Height;
            int width = MaximumOffset == 0 ? 0 : Theme.Scale(Metrics.SizeScroll, DeviceDpi);
            var bounds = new Rectangle(0, 0, Math.Max(0, ClientSize.Width - width), ClientSize.Height);
            bool resized = clip.Size != bounds.Size;
            clip.Bounds = bounds;
            content.Width = clip.ClientSize.Width;
            if (fitContentHeight && width > 0)
                content.Height = content.GetPreferredSize(new Size(Math.Max(1, content.Width), 0)).Height;
            rail.Bounds = new Rectangle(clip.Right, 0, width, ClientSize.Height);
            rail.Visible = width != 0;
            ScrollTo(offset);
            if (resized && content.ContainsFocus)
            {
                var form = FindForm();
                var focused = form != null ? form.ActiveControl : null;
                if (focused != null && content.Contains(focused))
                    EnsureVisible(focused, EventArgs.Empty);
            }
            rail.Invalidate();
        }

        protected override void OnCreateControl()
        {
            base.OnCreateControl();
            if (watchingFocus) return;
            watchingFocus = true;
            WatchFocus(content);
        }

        private void WatchFocus(Control parent)
        {
            foreach (Control child in parent.Controls)
            {
                if (child.TabStop) child.Enter += EnsureVisible;
                WatchFocus(child);
            }
        }

        private void EnsureVisible(object sender, EventArgs e)
        {
            var control = (Control)sender;
            var visual = clip.PointToClient(control.PointToScreen(Point.Empty));
            if (visual.Y < 0) ScrollTo(offset + visual.Y);
            else if (visual.Y + control.Height > clip.Height)
                ScrollTo(offset + visual.Y + control.Height - clip.Height);
        }

        private void ScrollTo(int position)
        {
            int previous = offset;
            offset = Math.Max(0, Math.Min(MaximumOffset, position));
            if (content.Top != -offset) content.Top = -offset;
            if (previous != offset) rail.RefreshValue();
        }

        private void ScrollWheel(MouseEventArgs e)
        {
            if (MaximumOffset == 0) return;
            var handled = e as HandledMouseEventArgs;
            if (handled != null) handled.Handled = true;
            int lines = SystemInformation.MouseWheelScrollLines;
            int distance = lines < 0 ? ClientSize.Height : lines * Theme.Scale(14, DeviceDpi);
            wheelRemainder += e.Delta;
            int steps = wheelRemainder / SystemInformation.MouseWheelScrollDelta;
            wheelRemainder %= SystemInformation.MouseWheelScrollDelta;
            if (steps != 0) ScrollTo(offset - steps * distance);
        }

        protected override void OnMouseWheel(MouseEventArgs e)
        {
            ScrollWheel(e);
            base.OnMouseWheel(e);
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys key)
        {
            if (MaximumOffset > 0 && (key == Keys.PageUp || key == Keys.PageDown))
            {
                ScrollTo(offset + (key == Keys.PageDown ? ClientSize.Height : -ClientSize.Height));
                return true;
            }
            return base.ProcessCmdKey(ref msg, key);
        }

        private sealed class ScrollRail : Control
        {
            private readonly SettingsViewport owner;
            private int grab = -1;
            private bool hover;

            internal ScrollRail(SettingsViewport owner)
            {
                this.owner = owner;
                AccessibleRole = AccessibleRole.ScrollBar;
                Cursor = Cursors.Hand;
                TabStop = true;
                SetStyle(ControlStyles.Selectable | ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer |
                         ControlStyles.AllPaintingInWmPaint | ControlStyles.ResizeRedraw, true);
            }

            private Rectangle Thumb()
            {
                int inset = Theme.Scale(2, DeviceDpi);
                int size = Math.Min(Height, Math.Max(Theme.Scale(24, DeviceDpi),
                    (int)Math.Round(Height * (double)Height / Math.Max(1, owner.content.Height))));
                int top = owner.MaximumOffset == 0 ? 0 :
                    (int)Math.Round((Height - size) * (double)owner.offset / owner.MaximumOffset);
                return new Rectangle(inset, top, Math.Max(0, Width - 2 * inset), size);
            }

            protected override void OnPaint(PaintEventArgs e)
            {
                base.OnPaint(e);
                var bounds = Thumb();
                if (bounds.Width <= 0 || bounds.Height <= 0) return;
                e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
                using (var shape = Theme.Rounded(bounds, Theme.Scale(3, DeviceDpi)))
                using (var fill = new SolidBrush(Focused || hover || Capture ? Theme.Muted : Theme.Edge))
                    e.Graphics.FillPath(fill, shape);
            }

            protected override void OnMouseDown(MouseEventArgs e)
            {
                base.OnMouseDown(e);
                if (e.Button != MouseButtons.Left) return;
                Focus();
                var thumb = Thumb();
                if (e.Y < thumb.Top || e.Y >= thumb.Bottom)
                {
                    owner.ScrollTo(owner.offset + (e.Y < thumb.Top ? -Height : Height));
                    return;
                }
                grab = e.Y - thumb.Top;
                Capture = true;
                Invalidate();
            }

            protected override void OnMouseMove(MouseEventArgs e)
            {
                base.OnMouseMove(e);
                if (grab < 0 || !Capture) return;
                int travel = Height - Thumb().Height;
                if (travel > 0)
                    owner.ScrollTo((int)Math.Round(owner.MaximumOffset * (e.Y - grab) / (double)travel));
            }

            protected override void OnMouseUp(MouseEventArgs e)
            {
                base.OnMouseUp(e);
                if (e.Button == MouseButtons.Left && Capture) Capture = false;
            }

            protected override void OnMouseCaptureChanged(EventArgs e) { base.OnMouseCaptureChanged(e); if (!Capture) grab = -1; Invalidate(); }
            protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
            protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = false; Invalidate(); }
            protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
            protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }

            protected override void OnMouseWheel(MouseEventArgs e)
            {
                owner.ScrollWheel(e);
                base.OnMouseWheel(e);
            }

            protected override bool ProcessCmdKey(ref Message msg, Keys key)
            {
                int step = Theme.Scale(14, DeviceDpi);
                switch (key)
                {
                    case Keys.Up: owner.ScrollTo(owner.offset - step); return true;
                    case Keys.Down: owner.ScrollTo(owner.offset + step); return true;
                    case Keys.Home: owner.ScrollTo(0); return true;
                    case Keys.End: owner.ScrollTo(owner.MaximumOffset); return true;
                    default: return base.ProcessCmdKey(ref msg, key);
                }
            }

            internal void RefreshValue()
            {
                Invalidate();
                if (IsHandleCreated) AccessibilityNotifyClients(AccessibleEvents.ValueChange, -1);
            }

            protected override AccessibleObject CreateAccessibilityInstance() { return new ScrollAccessibleObject(this); }

            private sealed class ScrollAccessibleObject : ControlAccessibleObject
            {
                private readonly ScrollRail rail;

                internal ScrollAccessibleObject(ScrollRail rail) : base(rail) { this.rail = rail; }

                public override string Value
                {
                    get { int position = rail.owner.offset; return position.ToString(System.Globalization.CultureInfo.InvariantCulture); }
                    set { int position; if (int.TryParse(value, out position)) rail.owner.ScrollTo(position); }
                }
            }
        }
    }
}
