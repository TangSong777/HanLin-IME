using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal sealed class CorrectionSettings
    {
        private const string ConfigName = "hanlin-correction.yaml";
        private const string HabitsName = "hanlin-habits.yaml";
        private const string EmptyHabits = "# HanLin habits v1\n";
        private readonly HostActions host;
        private readonly Form owner;
        private readonly string config, habits, initial, loaded;
        private readonly Dictionary<string, int> values = new Dictionary<string, int>();
        private readonly SettingsCheck enabled, comments, learn;
        private readonly List<SettingsCheck> edits = new List<SettingsCheck>();
        private readonly NumericUpDown length, operations;
        private readonly InkField sample = Theme.Field("原始拼音");
        private readonly InkField output = Theme.Field("候选与纠错路径");
        private readonly InkButton test = new InkButton("测试");
        private int strength;
        internal readonly SettingsCard Options, Preview, Habits;

        internal CorrectionSettings(HostActions host, Form owner)
        {
            this.host = host;
            this.owner = owner;
            config = Path.Combine(host.DirectoryPath, ConfigName);
            habits = Path.Combine(host.DirectoryPath, HabitsName);
            loaded = File.Exists(config) ? File.ReadAllText(config) : "";
            foreach (string line in loaded.Split('\n'))
            {
                string[] pair = line.Split(':');
                int number;
                if (pair.Length == 2 && int.TryParse(pair[1], out number))
                    values[pair[0].Trim()] = number;
            }
            var panel = Theme.Layout(1, 32, 40, 34, 34, 40, 32);
            Options = new SettingsCard("智能拼音纠错", 212, panel);
            enabled = new SettingsCheck("启用整句纠错", Read("enabled", 1) != 0);
            comments = new SettingsCheck("右键菜单显示纠错说明", Read("comments", 1) != 0);
            var switches = Theme.Layout(2, 0);
            switches.Controls.Add(enabled);
            switches.Controls.Add(comments);
            panel.Controls.Add(switches, 0, 0);
            var choices = Theme.Layout(3, 0);
            strength = Math.Max(0, Math.Min(2, Read("strength", 1)));
            foreach (string name in new[] { "保守", "标准", "积极" })
            {
                int index = choices.Controls.Count;
                var button = new InkButton(name) { Selected = index == strength };
                button.Click += (s, e) =>
                {
                    strength = index;
                    foreach (InkButton item in choices.Controls)
                    {
                        item.Selected = item == button;
                        item.Invalidate();
                    }
                };
                choices.Controls.Add(button);
            }
            panel.Controls.Add(choices, 0, 1);
            int mask = Read("edits", 63);
            var types = new[] { "重复按键", "相邻错序", "键盘邻键", "漏按字母", "多按字母", "跨音节错序" };
            for (int row = 0; row < 2; row++)
            {
                var group = Theme.Layout(3, 0);
                for (int i = 0; i < 3; i++)
                {
                    int bit = edits.Count;
                    var option = new SettingsCheck(types[bit], (mask & (1 << bit)) != 0);
                    edits.Add(option);
                    group.Controls.Add(option);
                }
                panel.Controls.Add(group, 0, row + 2);
            }
            var limits = Theme.Layout(4, 0);
            length = Limit("最长拼音", Read("length", 96), 6, 96);
            operations = Limit("每句最多修正", Read("operations", 12), 1, 12);
            limits.Controls.Add(Theme.Label("最长拼音（字母）", Theme.Small));
            limits.Controls.Add(length);
            limits.Controls.Add(Theme.Label("每句最多修正", Theme.Small));
            limits.Controls.Add(operations);
            panel.Controls.Add(limits, 0, 4);
            learn = new SettingsCheck("学习已确认的纠错和常用搭配", Read("learn", 1) != 0);
            panel.Controls.Add(learn, 0, 5);
            enabled.CheckedChanged += (s, e) =>
            {
                choices.Enabled = limits.Enabled = comments.Enabled = enabled.Checked;
                foreach (var edit in edits) edit.Enabled = enabled.Checked;
            };
            choices.Enabled = limits.Enabled = comments.Enabled = enabled.Checked;
            foreach (var edit in edits) edit.Enabled = enabled.Checked;
            initial = Encode();

            var preview = Theme.Layout(1, 42, 128);
            Preview = new SettingsCard("离线测试 · 使用当前选项与随包词库", 170, preview);
            var linePanel = Theme.Layout(2, 0);
            linePanel.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            linePanel.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 88);
            sample.Text = "qingbangwodakkaizhegewenjian";
            sample.ImeMode = ImeMode.Disable;
            linePanel.Controls.Add(sample);
            linePanel.Controls.Add(test);
            preview.Controls.Add(linePanel, 0, 0);
            output.MakeReadOnlyOutput();
            preview.Controls.Add(output, 0, 1);
            test.Click += async (s, e) =>
            {
                string code = sample.Text.Trim().ToLowerInvariant().Replace(" ", "");
                if (!Regex.IsMatch(code, "^[a-z']{1,96}$"))
                {
                    output.Text = "请输入 1–96 个拼音字母，可用英文单引号分隔音节。";
                    return;
                }
                test.Enabled = false;
                output.Text = "正在生成候选…";
                string options = Encode();
                try
                {
                    string result = await Task.Run(() => RunPreview(code, options));
                    if (!owner.IsDisposed) output.Text = result;
                }
                catch (Exception error)
                {
                    if (!owner.IsDisposed) output.Text = "测试失败。" + error.Message;
                }
                finally { if (!owner.IsDisposed) test.Enabled = true; }
            };

            var manage = Theme.Layout(3, 0);
            Habits = new SettingsCard("纠错习惯与搭配统计", 40, manage);
            AddAction(manage, "导出…", Export);
            AddAction(manage, "导入…", Import);
            AddAction(manage, "清除…", () => ReplaceHabits(EmptyHabits, "清除"));
        }

        private int Read(string key, int fallback)
        {
            int value;
            return values.TryGetValue(key, out value) ? value : fallback;
        }

        private static NumericUpDown Limit(string name, int value, int min, int max)
        {
            return new NumericUpDown {
                AccessibleName = name, Minimum = min, Maximum = max,
                Value = Math.Max(min, Math.Min(max, value)), Font = Theme.Body,
                ForeColor = Theme.Ink, BackColor = Theme.Paper, Dock = DockStyle.Fill,
                BorderStyle = BorderStyle.FixedSingle, Margin = new Padding(4, 7, 18, 4)
            };
        }

        private string Encode()
        {
            int mask = 0;
            for (int i = 0; i < edits.Count; i++) if (edits[i].Checked) mask |= 1 << i;
            return string.Format("enabled: {0}\nstrength: {1}\nedits: {2}\nlength: {3}\noperations: {4}\ncomments: {5}\nlearn: {6}\n",
                enabled.Checked ? 1 : 0, strength, mask, length.Value, operations.Value,
                comments.Checked ? 1 : 0, learn.Checked ? 1 : 0);
        }

        internal void Save(System.Action saveOther)
        {
            var content = Encode();
            if (content == initial) { saveOther(); return; }
            if ((File.Exists(config) ? File.ReadAllText(config) : "") != loaded)
                throw new InvalidOperationException("纠错选项已更新，请重新打开设置。");
            WordStore.Write(config, Encoding.UTF8.GetBytes(content));
            try { saveOther(); }
            catch
            {
                if (File.ReadAllText(config) == content)
                {
                    if (loaded.Length == 0) File.Delete(config);
                    else WordStore.Write(config, Encoding.UTF8.GetBytes(loaded));
                }
                throw;
            }
        }

        private string RunPreview(string code, string options)
        {
            string folder = Path.Combine(Path.GetTempPath(), "HanLin-preview-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(Path.Combine(folder, "build"));
            try
            {
                File.WriteAllText(Path.Combine(folder, "pinyin.txt"), code);
                File.WriteAllText(Path.Combine(folder, ConfigName), options);
                if (File.Exists(habits)) File.Copy(habits, Path.Combine(folder, HabitsName));
                var start = new ProcessStartInfo(host.Executable,
                    "--preview-pinyin \"" + folder + "\" \"" + host.Shared.TrimEnd('\\') + "\"") {
                    CreateNoWindow = true, UseShellExecute = false,
                    RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8
                };
                string report;
                using (var process = Process.Start(start))
                {
                    var pending = process.StandardOutput.ReadToEndAsync();
                    if (!process.WaitForExit(15000))
                    {
                        process.Kill();
                        process.WaitForExit();
                        throw new IOException("测试进程超时。");
                    }
                    if (process.ExitCode != 0) throw new IOException("无法载入测试词库。");
                    report = pending.GetAwaiter().GetResult();
                }
                var sections = report.Replace("\r", "").Split(new[] { "\n\n" }, 2, StringSplitOptions.None);
                var details = new Dictionary<string, string>();
                if (sections.Length == 2)
                    foreach (string line in sections[1].Split('\n'))
                    {
                        var fields = line.Split('\t');
                        if (fields.Length == 4)
                            details[fields[0]] = "  " + fields[2].Trim() + "  代价 " + fields[1];
                    }
                var lines = sections[0].Split('\n');
                var result = new StringBuilder("原始拼音  " + lines[0]);
                for (int i = 1; i < lines.Length; i++)
                {
                    string detail;
                    result.AppendLine().Append(i).Append("  ").Append(lines[i]);
                    if (details.TryGetValue(lines[i], out detail)) result.Append(detail);
                }
                return result.ToString();
            }
            finally { Directory.Delete(folder, true); }
        }

        private void AddAction(TableLayoutPanel panel, string text, System.Action action)
        {
            var button = new InkButton(text);
            button.Click += (s, e) =>
            {
                try { action(); }
                catch (Exception error) { Notice.Show(owner, "纠错习惯", error.Message); }
            };
            panel.Controls.Add(button);
        }

        private void Export()
        {
            using (var dialog = new SaveFileDialog { FileName = HabitsName, Filter = "寒淋学习数据|*.yaml" })
            {
                if (dialog.ShowDialog(owner) == DialogResult.OK)
                    WordStore.Write(dialog.FileName, File.Exists(habits) ? File.ReadAllBytes(habits) :
                                    Encoding.UTF8.GetBytes(EmptyHabits));
            }
        }

        private void Import()
        {
            using (var dialog = new OpenFileDialog { Filter = "寒淋学习数据|*.yaml" })
            {
                if (dialog.ShowDialog(owner) != DialogResult.OK) return;
                if (new FileInfo(dialog.FileName).Length > 1048576) throw new IOException("学习文件过大。");
                string text = File.ReadAllText(dialog.FileName).Replace("\r", "");
                var lines = text.TrimEnd('\n').Split('\n');
                if (lines.Length > 8193 || lines[0] != EmptyHabits.TrimEnd('\n') ||
                    lines.Skip(1).Any(line => !Regex.IsMatch(line,
                      @"^(e_[a-z]{1,12}_[a-z]{1,12}|[pr]_\d{1,20}|b_\d{1,20}_\d{1,20}|t_\d{1,20}_\d{1,20}_\d{1,20}): \d{1,7} \d{1,7} \d{1,6}$")))
                    throw new IOException("请选择从寒淋导出的学习文件。");
                ReplaceHabits(text, "导入");
            }
        }

        private void ReplaceHabits(string text, string action)
        {
            if (Notice.Confirm(owner, action + "学习数据", "将立即替换本机纠错习惯与搭配统计。", action))
                WordStore.Write(habits, Encoding.UTF8.GetBytes(text));
        }
    }
}
