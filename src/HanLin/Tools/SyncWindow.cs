using System;
using System.Drawing;
using System.Globalization;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal sealed class SyncWindow : HanLinForm
    {
        private readonly HostActions host;
        private readonly InkField server = Theme.Field("服务器地址");
        private readonly InkField code = Theme.Field("六位动态验证码");
        private readonly Label status = Theme.Label("", Theme.Small, Theme.Ink);
        private readonly InkButton primary = new InkButton("立即同步", true) { Margin = Padding.Empty };
        private readonly TableLayoutPanel pairing;
        private readonly TableLayoutPanel fields;
        private readonly SettingsCard pairingCard;
        private readonly SettingsViewport viewport;
        private bool paired, busy;

        internal SyncWindow(HostActions host, Form owner = null) : base("云同步", new Size(500, 432))
        {
            this.host = host;
            Text = "寒淋输入法 · 云同步";
            ShowInTaskbar = owner == null;
            var work = (owner == null ? Screen.FromPoint(Cursor.Position) : Screen.FromControl(owner)).WorkingArea;
            StartPosition = FormStartPosition.Manual;
            Location = work.Location;
            var state = host.ReadCloudSyncState();
            object configuredServer = null;
            if (state != null) state.TryGetValue("server", out configuredServer);
            string saved = configuredServer as string;
            paired = !string.IsNullOrWhiteSpace(saved);
            server.Text = saved ?? "https://sync.yanghanlin.cn";
            code.MaskInput();
            Body.Padding = Padding.Empty;
            var layout = Theme.Layout(1, 0, 58);
            var canvas = new Panel { Dock = DockStyle.Fill, BackColor = Theme.Workspace, Margin = Padding.Empty,
                Padding = new Padding(20, 12, 20, 0) };
            layout.Controls.Add(canvas, 0, 0);
            status.Font = Theme.Body;
            status.TextAlign = ContentAlignment.TopLeft;
            status.TextChanged += (sender, args) =>
            {
                status.AccessibleDescription = status.Text;
                Tips.Add(status, status.Text);
            };
            var summary = new SettingsCard("同步状态", 54, status) { Margin = new Padding(0, 0, 0, 10) };
            pairing = Theme.Layout(1, 21, 32, 21, 32);
            pairing.Controls.Add(Theme.Label("服务器地址", Theme.Body, Theme.Muted), 0, 0);
            pairing.Controls.Add(server, 0, 1);
            pairing.Controls.Add(Theme.Label("Authenticator 六位动态验证码", Theme.Body, Theme.Muted), 0, 2);
            pairing.Controls.Add(code, 0, 3);
            pairingCard = new SettingsCard("设备配对", 106, pairing) { Margin = new Padding(0, 0, 0, 10) };
            var hint = Theme.Label("每天自动同步配置、短语和词频，可在设置关闭。应用云端改动前会备份。",
                Theme.Body, Theme.Muted);
            hint.AutoEllipsis = false;
            hint.TextAlign = ContentAlignment.TopLeft;
            fields = Theme.Layout(1, summary.Height + 10, pairingCard.Height + 10, 62);
            fields.Padding = new Padding(0, 0, 4, 0);
            fields.Height = summary.Height + pairingCard.Height + 82;
            fields.Controls.Add(summary, 0, 0);
            fields.Controls.Add(pairingCard, 0, 1);
            fields.Controls.Add(hint, 0, 2);
            viewport = new SettingsViewport(fields) { BackColor = Theme.Workspace };
            canvas.Controls.Add(viewport);

            var footer = Theme.Layout(2, 36);
            footer.Padding = new Padding(20, 10, 20, 12);
            footer.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            footer.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 106);
            primary.Click += (sender, args) => ActivateAction();
            AcceptButton = primary;
            footer.Controls.Add(primary, 1, 0);
            layout.Controls.Add(footer, 0, 1);
            Body.Controls.Add(layout);
            SetPairing(paired);
            if (paired)
            {
                object value;
                DateTimeOffset lastSync;
                if (state.TryGetValue("pendingMerge", out value) && Equals(value, true))
                    status.Text = "词频待合并。请先使用寒淋输入法输入并选词，再重试同步。";
                else if (state.TryGetValue("lastSync", out value) &&
                    DateTimeOffset.TryParse(value as string, CultureInfo.InvariantCulture, DateTimeStyles.None, out lastSync))
                    status.Text = "上次同步：" + lastSync.ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss");
                else
                    status.Text = "已配对，等待首次同步。";
            }
            Load += (sender, args) =>
            {
                int margin = Theme.Scale(24, DeviceDpi);
                int width = Math.Min(Width, Math.Max(1, work.Width - margin));
                int height = Math.Min(Height, Math.Max(1, work.Height - margin));
                var anchor = owner == null ? work : owner.Bounds;
                int x = Math.Max(work.Left, Math.Min(anchor.Left + (anchor.Width - width) / 2, work.Right - width));
                int y = Math.Max(work.Top, Math.Min(anchor.Top + (anchor.Height - height) / 2, work.Bottom - height));
                Bounds = new Rectangle(x, y, width, height);
            };
            Shown += (sender, args) =>
            {
                var job = host.CloudSyncJob;
                if (job != null && !job.IsCompleted) Observe(job, host.CloudSyncOperation);
                else if (!paired) code.Focus();
            };
        }

        private void SetPairing(bool enabled)
        {
            paired = enabled;
            primary.Text = primary.AccessibleName = paired ? "立即同步" : "配对";
            pairingCard.Visible = !paired;
            fields.RowStyles[1].Height = paired ? 0 : Theme.Scale(pairingCard.LayoutHeight + 10, DeviceDpi);
            fields.Height = (int)Math.Ceiling(fields.RowStyles[0].Height + fields.RowStyles[1].Height + fields.RowStyles[2].Height);
            viewport.PerformLayout();
            if (!paired) status.Text = "输入手机 Authenticator 上显示的当前验证码。";
        }

        private void ActivateAction()
        {
            if (paired) { Run("sync"); return; }
            string secret = code.Text.Trim();
            if (!Regex.IsMatch(secret, "^(?:[0-9]{6}|[A-Za-z0-9-]{8,32})$"))
            {
                status.Text = "请输入 Authenticator 的六位动态验证码。";
                return;
            }
            code.Text = "";
            Run("pair", secret);
        }

        private void Run(string operation, string secret = null)
        {
            if (busy) return;
            host.StartCloudSync(operation, server.Text.Trim(), secret);
            Observe(host.CloudSyncJob, host.CloudSyncOperation);
        }

        private async void Observe(Task<Tuple<int, string>> job, string operation)
        {
            busy = true;
            primary.Enabled = pairing.Enabled = false;
            status.Text = operation == "pair" ? "正在配对，关闭窗口后会继续。" : "正在同步配置和词库，关闭窗口后会继续。";
            try
            {
                var result = await job;
                if (IsDisposed || Disposing || !Visible) return;
                if (result.Item1 != 0)
                {
                    if (result.Item2.Contains("重新配对")) SetPairing(false);
                    status.Text = result.Item2;
                    return;
                }
                if (operation == "pair")
                {
                    SetPairing(true);
                    status.Text = "配对成功。可以开始同步。";
                    return;
                }
                var lines = result.Item2.Split(new[] { "\r\n", "\n" }, StringSplitOptions.RemoveEmptyEntries);
                var info = Array.Find(lines, line => line.Contains("等待合并") || line.Contains("词频待合并"));
                status.Text = info ?? "配置和词库同步完成。";
            }
            catch (Exception ex)
            {
                if (!IsDisposed && !Disposing && Visible)
                    status.Text = "无法运行同步工具。\r\n" + ex.Message;
            }
            finally
            {
                busy = false;
                if (!IsDisposed && !Disposing && Visible)
                {
                    primary.Enabled = pairing.Enabled = true;
                    if (!paired) code.Focus();
                }
            }
        }
    }
}
