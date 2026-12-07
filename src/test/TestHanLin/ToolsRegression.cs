using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows.Forms;
using Wpf = System.Windows;
using WpfControls = System.Windows.Controls;

namespace HanLin.Tools
{
    internal static class ToolsRegression
    {
        [STAThread]
        private static int Main(string[] args)
        {
            if (args.Length != 1) return 2;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            var directory = Path.Combine(args[0], "tools-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(directory);
            var today = new DateTime(2026, 11, 25);
            var log = Path.Combine(directory, "stats.log");
            Check(TypingStats.Read(log, today).Total == 0, "missing statistics");
            File.WriteAllLines(log, new[] {
                "2026-10-31\t7", "2026-11-22\t19", "2026-11-23\t42", "2026-11-25\t35",
                "2026-11-25\t65", "2026-11-25\t-43", "2026-11-26\t400", "2026-11-31\t80", "broken"
            });
            var stats = TypingStats.Read(log, today);
            Check(stats.Today == 100 && stats.Week == 142 && stats.Month == 161 && stats.Total == 168, "day, week, month and total");
            Check(stats.On(today.AddDays(-1)) == 0 && stats.Days.Count == 4, "gaps and invalid rows");

            var words = new WordStore(directory);
            File.WriteAllLines(words.Pathname, new[] { "# comment", "ChatGPT\tCHATGPT\t15\tnote", "chatgpt\tchatgpt\t15\tnote",
                "一条\tyitiao", "Codec\tcodec\t10", "CODEC\tCODEC\t20" });
            var before = words.Read();
            Check(before.Entries.Length == 3 && before.Entries[0].Code == "chatgpt", "case-insensitive listing");
            var normalized = WordStore.Normalize(before.Lines);
            Check(normalized.Count(line => line.StartsWith("ChatGPT\tchatgpt")) == 1 &&
                normalized.Count(line => line.IndexOf("codec", StringComparison.OrdinalIgnoreCase) >= 0) == 2, "keep conflicting weights");
            Reject(() => words.Edit(before.Revision, null, false, "CHATGPT", "", ""), "duplicate");
            var added = words.Edit(before.Revision, null, false, "Demo12", "", "");
            Check(added.Entries.Any(entry => entry.Code == "demo12"), "auto lowercase English code");
            Reject(() => words.Edit(before.Revision, null, false, "Other", "", ""), "stale revision");
            var changed = words.Edit(added.Revision, before.Entries[0].Key, false, "ChatGPT", "chatgpt", "23");
            Check(changed.Lines.Contains("ChatGPT\tchatgpt\t23\tnote") &&
                !changed.Lines.Any(line => line.StartsWith("chatgpt\t")), "editing preserves suffix and merges aliases");
            var after = words.Edit(changed.Revision, added.Entries.Last().Key, true, "", "", "");
            Check(after.Entries.Length == 3 && after.Lines[0] == "# comment", "delete preserves unrelated rows");
            var lookup = Path.Combine(directory, "import.tsv");
            File.WriteAllLines(lookup, new[] { "导入词条\tdaoru\t12", "导入词条\tdaoru\t12", "ChatGPT\tchatgpt\t51" });
            var import = words.PreviewImport(lookup);
            Check(import.Additions.Length == 1 && import.DuplicateCount == 1 && import.ConflictCount == 1,
                "batch import previews duplicate entries and conflicting weights");
            words.ApplyImport(import);
            Check(words.PreviewImport(lookup).Additions.Length == 0, "re-import does not add another entry");
            var mixed = WordStore.Utf8.GetString(WordStore.MixedDictionary(new[] { "ChatGPT\tCHATGPT",
                "Ubuntu\tubuntu", "Utility\tutility", "ESP32\tesp32", "ChatGPT\tchatgpt" }));
            Check(mixed.Contains("ChatGPT\tchatgpt\t1000") && mixed.Contains("Ubuntu\tubuntu\t1000") &&
                !mixed.Contains("Utility") &&
                mixed.Split(new[] { "ESP32\tesp32" }, StringSplitOptions.None).Length == 2, "mixed dictionary filters and deduplicates");

            File.WriteAllLines(log, Enumerable.Range(0, 10).Select(index =>
                DateTime.Today.AddDays(-index).ToString("yyyy-MM-dd") + "\t" + (1284 + 157 * index % 1209)));
            var host = new HostActions(directory, directory, directory);
            Action selected = Action.None;
            using (var menu = Program.CreateTrayMenu(host, item => selected = item))
            {
                Check(menu.Items[0].Text == "今日打字  " + host.Stats().Today.ToString("N0") && !menu.Items[0].Enabled,
                    "tray displays the current count as text");
                var entries = menu.Items.OfType<ToolStripMenuItem>().Skip(1).ToArray();
                Check(entries.Select(item => item.Text).SequenceEqual(new[] { "打字统计", "词库管理", "设置…", "打开数据文件夹" }),
                    "tray menu entries");
                entries[0].PerformClick();
                Check(selected == Action.Stats, "tray opens the statistics window");
            }
            var history = new StatsWindow(host);
            try
            {
                var frame = (Wpf.FrameworkElement)history.Content;
                var trend = (WpfControls.DataGrid)frame.FindName("Trend");
                var total = (WpfControls.TextBlock)frame.FindName("Total");
                Check(total.Text == host.Stats().Total.ToString("N0") && trend.Items.Count == 14,
                    "statistics window shows the previous log and 14 calendar days");
                ((WpfControls.Button)frame.FindName("Range30")).RaiseEvent(new Wpf.RoutedEventArgs(WpfControls.Button.ClickEvent));
                Check(trend.Items.Count == 30, "statistics window can select 30 calendar days");
            }
            finally { history.Close(); }
            using (var manager = new WordWindow(host)) Render(manager, Path.Combine(directory, "words.png"));
            using (var settings = new SettingsWindow(host)) Render(settings, Path.Combine(directory, "settings.png"));
            Console.WriteLine("HanLin tools regression: PASS");
            Console.WriteLine("Heading font: " + Theme.Heading.FontFamily.Name);
            Console.WriteLine(directory);
            return 0;
        }

        private static void Render(Form window, string path)
        {
            var create = typeof(Control).GetMethod("CreateControl", BindingFlags.Instance | BindingFlags.NonPublic,
                null, new[] { typeof(bool) }, null);
            create.Invoke(window, new object[] { true });
            window.PerformLayout();
            using (var bitmap = new Bitmap(window.Width, window.Height))
            {
                window.DrawToBitmap(bitmap, window.ClientRectangle);
                bitmap.Save(path, ImageFormat.Png);
            }
        }

        private static void Reject(System.Action action, string label)
        {
            try { action(); }
            catch (InvalidOperationException) { return; }
            throw new InvalidOperationException("Expected rejection: " + label);
        }

        private static void Check(bool result, string label)
        {
            if (!result) throw new InvalidOperationException("Regression: " + label);
        }

    }
}
