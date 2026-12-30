using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal enum Action { None, Stats, Words, Settings, CloudSync }

    internal sealed class WordWindow : HanLinForm
    {
        private readonly HostActions host;
        private readonly DataGridView table = Theme.Grid();
        private readonly InkField search = Theme.Field("查找词条或编码");
        private readonly InkField word = Theme.Field("标准词");
        private readonly InkField code = Theme.Field("编码");
        private readonly InkField weight = Theme.Field("权重");
        private readonly Label status = Theme.Label("", Theme.Small, Theme.Muted);
        private readonly Label editorTitle = Theme.Label("添加词条", Theme.Heading);
        private readonly InkButton save = new InkButton("添加", true);
        private readonly InkButton delete = new InkButton("删除");
        private WordSnapshot snapshot;
        private WordEntry[] orderedEntries;
        private WordEntry[] visibleEntries = new WordEntry[0];
        private int sortColumn = -1;
        private bool sortAscending = true;
        private WordEntry selected;
        private bool busy;

        internal WordWindow(HostActions host) : base("词库管理", new Size(860, 546))
        {
            Tips.AddGrid(table);
            this.host = host;
            host.Words.Seed(Path.Combine(host.Preset, "custom_phrase.txt"));
            var layout = Theme.Layout(1, 43, 0, 47);
            var top = Theme.Layout(5, 0);
            top.ColumnStyles[0] = new ColumnStyle(SizeType.Absolute, 132);
            top.ColumnStyles[1] = new ColumnStyle(SizeType.Percent, 100);
            top.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 62);
            top.ColumnStyles[3] = new ColumnStyle(SizeType.Absolute, 93);
            top.ColumnStyles[4] = new ColumnStyle(SizeType.Absolute, 110);
            top.Controls.Add(Theme.Label("查找词条或编码", Theme.Small, Theme.Muted), 0, 0);
            top.Controls.Add(search, 1, 0);
            var clear = new InkButton("清空") { Enabled = false, AccessibleName = "清空搜索词" };
            Tips.Add(clear, "清空搜索词 (Esc)");
            clear.Click += (sender, args) => ClearSearch();
            top.Controls.Add(clear, 2, 0);
            var reload = new InkButton("重新读取");
            Tips.Add(reload, "从数据文件夹重新读取自定义词条");
            reload.Click += (sender, args) => Act(Reload);
            top.Controls.Add(reload, 3, 0);
            var preferences = new InkButton("候选偏好…");
            preferences.Click += (sender, args) => Act(() => {
                using (var rules = new CandidateRulesWindow(host.DirectoryPath)) rules.ShowDialog(this);
            });
            top.Controls.Add(preferences, 4, 0);
            layout.Controls.Add(top, 0, 0);

            var panes = Theme.Layout(2, 0);
            panes.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            panes.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 250);
            table.Columns.Add("word", "标准词");
            table.Columns.Add("code", "编码");
            table.Columns.Add("weight", "权重");
            table.VirtualMode = true;
            foreach (DataGridViewColumn column in table.Columns)
                column.SortMode = DataGridViewColumnSortMode.Programmatic;
            table.CellValueNeeded += (sender, args) =>
            {
                if (args.RowIndex >= 0 && args.RowIndex < visibleEntries.Length)
                    args.Value = CellText(visibleEntries[args.RowIndex], args.ColumnIndex);
            };
            table.ColumnHeaderMouseClick += SortByColumn;
            table.Columns[0].FillWeight = table.Columns[1].FillWeight = 43;
            table.Columns[2].FillWeight = 14;
            table.Margin = new Padding(0, 4, 8, 3);
            panes.Controls.Add(table, 0, 0);

            var editor = Theme.Layout(1, 45, 23, 34, 23, 34, 23, 34, 42, 28);
            editor.BackColor = Theme.Tint;
            editor.Margin = new Padding(4, 4, 0, 3);
            editor.Padding = new Padding(11, 5, 11, 5);
            editor.Controls.Add(editorTitle, 0, 0);
            editor.Controls.Add(Theme.Label("标准词"), 0, 1);
            editor.Controls.Add(word, 0, 2);
            editor.Controls.Add(Theme.Label("编码 · 英文可留空"), 0, 3);
            editor.Controls.Add(code, 0, 4);
            editor.Controls.Add(Theme.Label("权重 · 留空使用默认值"), 0, 5);
            editor.Controls.Add(weight, 0, 6);
            var actions = Theme.Layout(3, 0);
            var reset = new InkButton("新建");
            reset.Click += (sender, args) => { SelectWord(null); word.Focus(); };
            save.Click += (sender, args) => Act(() => ChangeWord(false));
            delete.Click += (sender, args) =>
            {
                if (selected != null && Notice.Confirm(this, "删除词条", "删除「" + selected.Word + "」及其同编码记录？", "删除"))
                    Act(() => ChangeWord(true));
            };
            actions.Controls.Add(reset, 0, 0);
            actions.Controls.Add(delete, 1, 0);
            actions.Controls.Add(save, 2, 0);
            editor.Controls.Add(actions, 0, 7);
            editor.Controls.Add(Theme.Label("选中一行可编辑", Theme.Small, Theme.Muted), 0, 8);
            panes.Controls.Add(editor, 1, 0);
            layout.Controls.Add(panes, 0, 1);

            var footer = Theme.Layout(4, 0);
            footer.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            footer.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 86);
            footer.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 86);
            footer.ColumnStyles[3] = new ColumnStyle(SizeType.Absolute, 106);
            footer.Controls.Add(status, 0, 0);
            var importWords = new InkButton("导入词条…");
            importWords.Click += async (sender, args) => await TransferWords(true);
            footer.Controls.Add(importWords, 1, 0);
            var exportWords = new InkButton("导出词条…");
            exportWords.Click += async (sender, args) => await TransferWords(false);
            footer.Controls.Add(exportWords, 2, 0);
            var deploy = new InkButton("一键部署", true);
            Tips.Add(deploy, "应用已保存的词条和输入方案配置");
            deploy.Click += async (sender, args) => await DeployWords();
            footer.Controls.Add(deploy, 3, 0);
            layout.Controls.Add(footer, 0, 2);
            Body.Controls.Add(layout);
            search.TextChanged += (sender, args) =>
            {
                clear.Enabled = search.Text.Length > 0;
                RenderRows();
            };
            table.CellClick += (sender, args) =>
            {
                if (args.RowIndex >= 0 && args.RowIndex < visibleEntries.Length)
                    EditRow(args.RowIndex);
            };
            table.KeyDown += (sender, args) =>
            {
                if (args.KeyData == Keys.Enter && visibleEntries.Length > 0)
                {
                    FocusResult(Math.Max(0, table.CurrentCellAddress.Y), true);
                    args.SuppressKeyPress = true;
                }
                else if (args.KeyData == Keys.Up && table.CurrentCellAddress.Y == 0)
                {
                    FocusSearch();
                    args.SuppressKeyPress = true;
                }
            };
            Reload();
        }

        private void ShowStatus(string text, bool error = false)
        {
            status.Text = text;
            status.ForeColor = error ? Theme.Alert : Theme.Muted;
        }

        private void Act(System.Action action)
        {
            try { action(); }
            catch (Exception problem) { ShowStatus(problem.Message, true); }
        }

        private void Reload()
        {
            SetSnapshot(host.Words.Read());
        }

        private void SetSnapshot(WordSnapshot next)
        {
            snapshot = next;
            SelectWord(null);
            RefreshOrder();
        }

        private void RefreshOrder()
        {
            orderedEntries = OrderEntries(snapshot.Entries, sortColumn, sortAscending);
            RenderRows();
        }

        internal static WordEntry[] OrderEntries(WordEntry[] entries, int column, bool ascending)
        {
            if (column < 0) return entries;
            if (column == 2)
            {
                // Keep default and legacy weights last in either direction, without rewriting them.
                return entries.OrderBy(entry =>
                {
                    int value;
                    if (!int.TryParse(entry.Weight, NumberStyles.None, CultureInfo.InvariantCulture, out value))
                        return long.MaxValue;
                    return ascending ? value : -value;
                }).ToArray();
            }
            Func<WordEntry, string> key = entry => CellText(entry, column);
            return (ascending ? entries.OrderBy(key, StringComparer.CurrentCulture)
                : entries.OrderByDescending(key, StringComparer.CurrentCulture)).ToArray();
        }

        private void RenderRows()
        {
            if (snapshot == null) return;
            Tips.HideIfCurrent(table);
            string query = search.Text.Trim();
            visibleEntries = query.Length == 0 ? orderedEntries : orderedEntries.Where(item =>
                item.Word.IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0 ||
                item.Code.IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0).ToArray();
            int column = table.CurrentCell != null ? table.CurrentCell.ColumnIndex : 0;
            // A large drop in RowCount removes virtual rows one at a time.
            if (table.RowCount - visibleEntries.Length > visibleEntries.Length)
                table.Rows.Clear();
            table.RowCount = visibleEntries.Length;
            table.ClearSelection();
            int editing = selected == null ? -1 : Array.FindIndex(visibleEntries, entry => entry.Key == selected.Key);
            if (editing >= 0)
            {
                table.CurrentCell = table.Rows[editing].Cells[column];
                table.Rows[editing].Selected = true;
            }
            else
            {
                table.CurrentCell = null;
            }
            table.Invalidate();
            ShowStatus(visibleEntries.Length + " 条词条" +
                (selected != null && editing < 0 ? " · 当前词条不在筛选结果中" : ""));
        }

        private void SortByColumn(object sender, DataGridViewCellMouseEventArgs args)
        {
            if (args.Button != MouseButtons.Left || args.ColumnIndex < 0) return;
            if (sortColumn >= 0) table.Columns[sortColumn].HeaderCell.SortGlyphDirection = SortOrder.None;
            sortAscending = sortColumn != args.ColumnIndex || !sortAscending;
            sortColumn = args.ColumnIndex;
            RefreshOrder();
            table.Columns[sortColumn].HeaderCell.SortGlyphDirection = sortAscending ? SortOrder.Ascending : SortOrder.Descending;
        }

        private static string CellText(WordEntry entry, int column)
        {
            switch (column)
            {
                case 0: return entry.Word;
                case 1: return entry.Code;
                case 2: return entry.Weight;
                default: return "";
            }
        }

        private void SelectWord(WordEntry entry)
        {
            selected = entry;
            editorTitle.Text = entry == null ? "添加词条" : "编辑词条";
            word.Text = entry == null ? "" : entry.Word;
            code.Text = entry == null ? "" : entry.Code;
            weight.Text = entry == null ? "" : entry.Weight;
            save.Text = entry == null ? "添加" : "保存";
            save.AccessibleName = save.Text;
            delete.Enabled = entry != null;
            if (entry == null)
            {
                table.CurrentCell = null;
                table.ClearSelection();
            }
        }

        private void ChangeWord(bool remove)
        {
            SetSnapshot(host.Words.Edit(snapshot.Revision, selected == null ? null : selected.Key,
                remove, word.Text, code.Text, weight.Text));
            ShowStatus(remove ? "词条已删除，部署后生效。" : "词条已保存，部署后生效。");
        }

        private async Task TransferWords(bool importing)
        {
            string path;
            const string filters = "UTF-8 词条文件 (*.txt;*.tsv)|*.txt;*.tsv";
            using (FileDialog picker = importing ? (FileDialog)new OpenFileDialog() :
                new SaveFileDialog { FileName = "HanLin-词条.txt", DefaultExt = "txt" })
            {
                picker.Filter = filters;
                if (picker.ShowDialog(this) != DialogResult.OK) return;
                path = picker.FileName;
            }
            busy = true;
            Body.Enabled = false;
            ShowStatus(importing ? "正在校验词条…" : "正在导出词条…");
            try
            {
                if (!importing)
                {
                    int exported = await Task.Run(() => host.Words.Export(path));
                    ShowStatus("已导出 " + exported + " 条不重复的词条。");
                    return;
                }
                var plan = await Task.Run(() => host.Words.PreviewImport(path));
                string skipped = "跳过重复 " + plan.DuplicateCount + " 条，权重冲突 " + plan.ConflictCount + " 条。";
                if (plan.Additions.Length == 0) { ShowStatus("没有新词条。" + skipped); return; }
                if (!Notice.Confirm(this, "导入词条", "新增 " + plan.Additions.Length + " 条。" +
                    skipped + "\r\n保留现有词条，写入前会备份。", "导入"))
                {
                    ShowStatus("已取消导入。");
                    return;
                }
                SetSnapshot(await Task.Run(() => host.Words.ApplyImport(plan)));
                ShowStatus("新增 " + plan.Additions.Length + " 条，部署后生效。" + skipped);
            }
            catch (Exception error) { ShowStatus(error.Message, true); }
            finally { Body.Enabled = true; busy = false; }
        }

        private async Task DeployWords()
        {
            busy = true;
            Body.Enabled = false;
            ShowStatus("正在编译词库…");
            string revision = snapshot.Revision;
            try
            {
                string result = await Task.Run(() => host.Deploy(revision));
                Reload();
                ShowStatus(result);
            }
            catch (Exception failure) { ShowStatus(failure.Message, true); }
            finally { Body.Enabled = true; busy = false; }
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (busy && e.CloseReason == CloseReason.UserClosing) e.Cancel = true;
            base.OnFormClosing(e);
        }

        private void ClearSearch()
        {
            search.Text = "";
            search.Focus();
        }

        private void FocusSearch()
        {
            search.Focus();
            search.SelectAll();
        }

        private void EditRow(int index)
        {
            if (visibleEntries[index] != selected)
                SelectWord(visibleEntries[index]);
        }

        private void FocusResult(int index, bool edit)
        {
            if (visibleEntries.Length == 0) return;
            table.CurrentCell = table.Rows[index].Cells[0];
            table.Rows[index].Selected = true;
            if (edit)
            {
                EditRow(index);
                word.Focus();
            }
            else table.Focus();
        }

        protected override bool ProcessCmdKey(ref Message message, Keys keys)
        {
            if (busy) return base.ProcessCmdKey(ref message, keys);
            if (keys == (Keys.Control | Keys.F))
                FocusSearch();
            else if (keys == Keys.Escape && search.Text.Length > 0)
                ClearSearch();
            else if (search.ContainsFocus && (keys == Keys.Down || keys == Keys.Up))
                FocusResult(keys == Keys.Up ? visibleEntries.Length - 1 : 0, false);
            else if (search.ContainsFocus && keys == Keys.Enter)
                FocusResult(Math.Max(0, table.CurrentCellAddress.Y), true);
            else
                return base.ProcessCmdKey(ref message, keys);
            return true;
        }
    }

    internal sealed class SettingsWindow : HanLinForm
    {
        private readonly SettingsTabs tabs = new SettingsTabs { Dock = DockStyle.Fill, Margin = Padding.Empty };

        internal SettingsWindow(HostActions host, Screen screen = null) : base("设置", new Size(600, 454))
        {
            Text = "寒淋输入法 · 设置";
            var work = (screen ?? Screen.FromPoint(Cursor.Position)).WorkingArea;
            StartPosition = FormStartPosition.Manual;
            Location = work.Location;
            Body.Padding = Padding.Empty;
            var layout = Theme.Layout(1, 0, 59);
            var content = new Panel { Dock = DockStyle.Fill, BackColor = Theme.Workspace,
                Padding = new Padding(20, 12, 20, 0), Margin = Padding.Empty };
            content.Controls.Add(tabs);
            layout.Controls.Add(content, 0, 0);
            var footerShell = Theme.Layout(1, 1, 1, 36);
            footerShell.RowStyles[1].Height = 0;
            footerShell.Padding = new Padding(20, 10, 20, 12);
            footerShell.BackColor = Theme.Paper;
            footerShell.Controls.Add(new Panel { Dock = DockStyle.Fill, BackColor = Theme.Line, Margin = Padding.Empty }, 0, 0);
            var saveError = Theme.Label("", Theme.Small, Theme.Alert);
            saveError.AccessibleRole = AccessibleRole.Alert;
            saveError.AutoEllipsis = false;
            saveError.Visible = false;
            footerShell.Controls.Add(saveError, 0, 1);
            var initial = host.ReadUiPreferences();
            var draft = new UiPreferences {
                FontPixels = initial.FontPixels, Animations = initial.Animations, StatsDays = initial.StatsDays
            };

            SettingsCard schemeCard, statsCard;
            var general = Group("输入方案", out schemeCard, 26, 38, 32);
            general.Controls.Add(Theme.Label(host.SchemaName()), 0, 0);
            var generalActions = Theme.Layout(2, 0);
            generalActions.ColumnStyles[0] = new ColumnStyle(SizeType.Absolute, 150);
            generalActions.ColumnStyles[1] = new ColumnStyle(SizeType.Percent, 100);
            Add(generalActions, 0, "编辑输入方案…", () => Edit(host, HostActions.SchemaPatch));
            general.Controls.Add(generalActions, 0, 1);
            var deployHint = Theme.Label("保存文件后，在「词库管理」中执行「一键部署」。", Theme.Small, Theme.Muted);
            deployHint.AutoEllipsis = false;
            general.Controls.Add(deployHint, 0, 2);
            var statistics = Group("打字统计", out statsCard, 24, 39);
            statistics.Controls.Add(Theme.Label("默认查看范围", Theme.Small, Theme.Muted), 0, 0);
            var ranges = Theme.Layout(3, 0);
            foreach (int days in new[] { 7, 14, 30 })
            {
                int span = days;
                var button = new InkButton(days + " 天") { Selected = draft.StatsDays == days };
                button.AccessibleDescription = button.Selected ? "已选" : "";
                button.Click += (sender, args) =>
                {
                    draft.StatsDays = span;
                    foreach (InkButton choice in ranges.Controls)
                    {
                        choice.Selected = choice == button;
                        choice.AccessibleDescription = choice.Selected ? "已选" : "";
                        choice.Invalidate();
                    }
                };
                ranges.Controls.Add(button);
            }
            statistics.Controls.Add(ranges, 0, 1);
            AddSection(tabs, "常规", schemeCard, statsCard);
            var correction = new CorrectionSettings(host, this);
            AddSection(tabs, "纠错", correction.Options, correction.Preview, correction.Habits);

            SettingsCard candidateCard, motionCard;
            var appearance = Group("候选窗", out candidateCard, 25, 24, 40, 30);
            var profileSkin = Path.Combine(host.DirectoryPath, "Skin", "skin.ini");
            var sharedSkin = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                "HanLin", "Skin", "skin.ini");
            string skinName = File.Exists(profileSkin) ? "用户目录皮肤" :
                File.Exists(sharedSkin) ? "系统共享皮肤" : "HanLin 暖白珊瑚";
            appearance.Controls.Add(Theme.Label("主题 · " + skinName), 0, 0);
            appearance.Controls.Add(Theme.Label("字体 · 宋体 / Arial"), 0, 1);
            var sizeRow = Theme.Layout(4, 0);
            sizeRow.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            sizeRow.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 38);
            sizeRow.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 56);
            sizeRow.ColumnStyles[3] = new ColumnStyle(SizeType.Absolute, 38);
            sizeRow.Controls.Add(Theme.Label("候选字号"), 0, 0);
            var smaller = new InkButton("−") { AccessibleName = "减小候选字号" };
            var larger = new InkButton("+") { AccessibleName = "增大候选字号" };
            var size = Theme.Label(draft.FontPixels + " px");
            size.TextAlign = ContentAlignment.MiddleCenter;
            System.Action updateSize = () =>
            {
                size.Text = draft.FontPixels + " px";
                smaller.Enabled = draft.FontPixels > 12;
                larger.Enabled = draft.FontPixels < 28;
            };
            smaller.Click += (sender, args) => { draft.FontPixels = Math.Max(12, draft.FontPixels - 1); updateSize(); };
            larger.Click += (sender, args) => { draft.FontPixels = Math.Min(28, draft.FontPixels + 1); updateSize(); };
            sizeRow.Controls.Add(smaller, 1, 0);
            sizeRow.Controls.Add(size, 2, 0);
            sizeRow.Controls.Add(larger, 3, 0);
            updateSize();
            appearance.Controls.Add(sizeRow, 0, 2);
            appearance.Controls.Add(Theme.Label("字号随显示缩放，保存后生效。", Theme.Small, Theme.Muted), 0, 3);
            var motion = Group("显示效果", out motionCard, 32);
            var animations = new SettingsCheck("启用界面动画", draft.Animations);
            animations.CheckedChanged += (sender, args) => draft.Animations = animations.Checked;
            motion.Controls.Add(animations, 0, 0);
            AddSection(tabs, "外观", candidateCard, motionCard);

            SettingsCard dataCard, syncCard;
            var data = Group("数据文件夹", out dataCard, 34, 40, 30);
            var directory = Theme.Field("数据文件夹");
            directory.ReadOnly = true;
            directory.Text = host.DirectoryPath;
            Tips.Add(directory, host.DirectoryPath);
            data.Controls.Add(directory, 0, 0);
            var buttons = Theme.Layout(2, 0);
            Add(buttons, 0, "打开数据文件夹", () => {
                Directory.CreateDirectory(host.DirectoryPath);
                using (Process.Start(new ProcessStartInfo(host.DirectoryPath) { UseShellExecute = true })) { }
            });
            Add(buttons, 1, "编辑进阶配置…", () => Edit(host, "hanlin.custom.yaml"));
            data.Controls.Add(buttons, 0, 1);
            var dataHint = Theme.Label("保存用户词库、方案配置和本地打字统计。", Theme.Small, Theme.Muted);
            dataHint.AutoEllipsis = false;
            data.Controls.Add(dataHint, 0, 2);

            var sync = Group("云同步", out syncCard, 32, 28, 39);
            bool initialAutoSync = host.AutoSyncEnabled;
            var autoSync = new SettingsCheck("每天自动云同步", initialAutoSync);
            sync.Controls.Add(autoSync, 0, 0);
            sync.Controls.Add(Theme.Label("配对后生效。关闭后仍可手动同步。", Theme.Small, Theme.Muted), 0, 1);
            var cloudRow = Theme.Layout(2, 0);
            cloudRow.ColumnStyles[0] = new ColumnStyle(SizeType.Absolute, 116);
            cloudRow.ColumnStyles[1] = new ColumnStyle(SizeType.Percent, 100);
            var cloud = new InkButton("云同步…");
            cloud.Click += (sender, args) => { using (var window = new SyncWindow(host, this)) window.ShowDialog(this); };
            cloudRow.Controls.Add(cloud, 0, 0);
            sync.Controls.Add(cloudRow, 0, 2);
            SettingsCard lexiconCard;
            var lexicon = Group("万象基础词表", out lexiconCard, 32, 28, 28, 38);
            bool initialAutoLexicon = host.AutoLexiconEnabled;
            var autoLexicon = new SettingsCheck("空闲时自动更新万象基础词表", initialAutoLexicon);
            lexicon.Controls.Add(autoLexicon, 0, 0);
            lexicon.Controls.Add(Theme.Label("每天检查官方版本。更新时保留学习记录和寒淋设置。", Theme.Small, Theme.Muted), 0, 1);
            var lexiconStatus = Theme.Label(host.LexiconStatus(), Theme.Small, Theme.Muted);
            lexicon.Controls.Add(lexiconStatus, 0, 2);
            var updateLexicon = new InkButton("检查并更新…");
            updateLexicon.Click += async (sender, args) => {
                updateLexicon.Enabled = false;
                updateLexicon.Text = "正在检查或更新…";
                try
                {
                    var result = await host.UpdateLexicon();
                    if (!IsDisposed)
                    {
                        lexiconStatus.Text = host.LexiconStatus();
                        Notice.Show(this, result.Item1 == 0 ? "万象词表" : "万象更新失败", result.Item2);
                    }
                }
                catch (Exception error)
                {
                    if (!IsDisposed) Notice.Show(this, "万象更新失败", error.Message);
                }
                finally
                {
                    if (!IsDisposed) { updateLexicon.Enabled = true; updateLexicon.Text = "检查并更新…"; }
                }
            };
            lexicon.Controls.Add(updateLexicon, 0, 3);
            AddSection(tabs, "数据", dataCard, syncCard, lexiconCard);

            SettingsCard aboutCard, shortcutCard;
            var about = Group("寒淋输入法", out aboutCard, 26);
            var version = typeof(SettingsWindow).Assembly.GetName().Version.ToString(3);
            about.Controls.Add(Theme.Label("版本 " + version, Theme.Small, Theme.Muted), 0, 0);
            var shortcuts = Group("快捷键", out shortcutCard, 30);
            shortcuts.Controls.Add(Theme.Label("Ctrl+F   在词库管理中搜索词条"), 0, 0);
            AddSection(tabs, "关于", aboutCard, shortcutCard);

            var footer = Theme.Layout(4, 0);
            footer.ColumnStyles[0] = new ColumnStyle(SizeType.Percent, 100);
            footer.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 84);
            footer.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 8);
            footer.ColumnStyles[3] = new ColumnStyle(SizeType.Absolute, 84);
            var cancel = new InkButton("取消") { Margin = Padding.Empty };
            cancel.Click += (sender, args) => Close();
            var save = new InkButton("保存", true) { Margin = Padding.Empty };
            save.Click += (sender, args) =>
            {
                try
                {
                    correction.Save(() => host.SaveUiPreferences(initial, draft,
                        initialAutoSync, autoSync.Checked, initialAutoLexicon, autoLexicon.Checked));
                    Close();
                }
                catch (Exception error)
                {
                    if (!(error is IOException) && !(error is UnauthorizedAccessException) &&
                        !(error is InvalidOperationException)) throw;
                    saveError.Text = "无法保存设置。请检查数据文件夹的权限或占用，再试一次。";
                    Tips.Add(saveError, error.Message);
                    footerShell.RowStyles[1].Height = Theme.Scale(38, DeviceDpi);
                    layout.RowStyles[1].Height = Theme.Scale(97, DeviceDpi);
                    saveError.Visible = true;
                }
            };
            AcceptButton = save;
            CancelButton = cancel;
            footer.Controls.Add(cancel, 1, 0);
            footer.Controls.Add(save, 3, 0);
            footerShell.Controls.Add(footer, 0, 2);
            layout.Controls.Add(footerShell, 0, 1);
            Body.Controls.Add(layout);
            Load += (sender, args) =>
            {
                int margin = Theme.Scale(24, DeviceDpi);
                int width = Math.Min(Width, Math.Max(1, work.Width - margin));
                int height = Math.Min(Height, Math.Max(1, work.Height - margin));
                Bounds = new Rectangle(work.X + (work.Width - width) / 2,
                    work.Y + (work.Height - height) / 2, width, height);
            };
            Shown += (sender, args) => tabs.FocusCurrentTab();
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys key)
        {
            if (key != (Keys.Control | Keys.Tab) && key != (Keys.Control | Keys.Shift | Keys.Tab))
                return base.ProcessCmdKey(ref msg, key);
            return tabs.SelectAdjacent((key & Keys.Shift) != 0 ? -1 : 1);
        }

        private static TableLayoutPanel Group(string name, out SettingsCard card, params float[] rows)
        {
            var content = Theme.Layout(1, rows);
            card = new SettingsCard(name, (int)rows.Sum(), content);
            return content;
        }

        private static void AddSection(SettingsTabs tabs, string title, params SettingsCard[] cards)
        {
            var rows = cards.Select(card => (float)card.LayoutHeight + 10).ToArray();
            var fields = Theme.Layout(1, rows);
            fields.BackColor = Theme.Workspace;
            fields.Padding = new Padding(0, 12, 4, 2);
            fields.Height = (int)rows.Sum() + fields.Padding.Vertical;
            for (int i = 0; i < cards.Length; ++i)
            {
                cards[i].Margin = new Padding(0, 0, 0, 10);
                fields.Controls.Add(cards[i], 0, i);
            }
            tabs.AddPage(title, new SettingsViewport(fields) { BackColor = Theme.Workspace });
        }

        private void Add(TableLayoutPanel row, int column, string title, System.Action action)
        {
            var button = new InkButton(title);
            Tips.Add(button, title == "打开数据文件夹" ? "在资源管理器中打开用户数据目录" : "用文本编辑器打开配置文件");
            button.Click += (sender, args) =>
            {
                try { action(); }
                catch (Exception error) { Notice.Show(this, "无法打开配置", error.Message); }
            };
            row.Controls.Add(button, column, 0);
        }

        private static void Edit(HostActions host, string name)
        {
            var file = Path.Combine(host.DirectoryPath, name);
            if (!File.Exists(file)) throw new FileNotFoundException("配置文件尚未生成。", file);
            var editor = Path.Combine(Environment.SystemDirectory, "notepad.exe");
            Process.Start(new ProcessStartInfo(editor, "\"" + file + "\"") { UseShellExecute = false }).Dispose();
        }

        private sealed class SettingsTabs : Panel
        {
            private readonly FlowLayoutPanel bar = new FlowLayoutPanel {
                Dock = DockStyle.Top, Height = 37, WrapContents = false,
                BackColor = Theme.Workspace, AccessibleName = "设置分类", AccessibleRole = AccessibleRole.PageTabList
            };
            private readonly Panel pages = new Panel { Dock = DockStyle.Fill, BackColor = Theme.Workspace };

            internal SettingsTabs()
            {
                Controls.Add(pages);
                Controls.Add(new Panel { Dock = DockStyle.Top, Height = 1, BackColor = Theme.Edge });
                Controls.Add(bar);
                bar.SizeChanged += (sender, args) => FitTabWidths();
            }

            internal void AddPage(string title, Control page)
            {
                var chip = new SettingTab(title);
                bar.Controls.Add(chip);
                page.Visible = false;
                pages.Controls.Add(page);
                chip.CheckedChanged += (sender, args) => {
                    page.Visible = chip.Checked;
                    if (chip.Checked) page.BringToFront();
                };
                if (bar.Controls.Count == 1) chip.Checked = true;
                FitTabWidths();
            }

            private void FitTabWidths()
            {
                int count = bar.Controls.Count;
                if (count == 0 || bar.ClientSize.Width == 0) return;
                int slot = bar.ClientSize.Width / count;
                int preferred = Theme.Scale(72, bar.DeviceDpi);
                foreach (Control tab in bar.Controls)
                    tab.Width = Math.Max(1, Math.Min(preferred, slot - tab.Margin.Horizontal));
            }

            internal void FocusCurrentTab()
            {
                var tab = bar.Controls.OfType<SettingTab>().FirstOrDefault(item => item.Checked);
                if (tab != null) tab.Focus();
            }

            internal bool SelectAdjacent(int step)
            {
                var choices = bar.Controls.OfType<SettingTab>().ToArray();
                if (choices.Length == 0) return false;
                int current = Array.FindIndex(choices, tab => tab.Checked);
                var next = choices[(current + choices.Length + step) % choices.Length];
                next.Checked = true;
                next.Focus();
                return true;
            }
        }

        private sealed class SettingTab : RadioButton
        {
            private bool hover;
            private bool pressed;

            internal SettingTab(string title)
            {
                Text = AccessibleName = title;
                AccessibleRole = AccessibleRole.PageTab;
                Appearance = System.Windows.Forms.Appearance.Button;
                Width = 72;
                Height = 32;
                Margin = new Padding(0, 0, 4, 5);
                FlatStyle = FlatStyle.Flat;
                Cursor = Cursors.Hand;
                SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint, true);
                CheckedChanged += (sender, args) => Invalidate();
                GotFocus += (sender, args) => Invalidate();
                LostFocus += (sender, args) => Invalidate();
            }

            protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
            protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = false; pressed = false; Invalidate(); }
            protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); pressed = true; Invalidate(); }
            protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); pressed = false; Invalidate(); }

            protected override void OnPaint(PaintEventArgs e)
            {
                var graphics = e.Graphics;
                graphics.Clear(Theme.Workspace);
                var bounds = new Rectangle(0, 0, Width - 1, Height - 1);
                if (bounds.Width <= 0 || bounds.Height <= 0) return;
                graphics.SmoothingMode = SmoothingMode.AntiAlias;
                Color background = pressed ? Theme.Press : Checked ? Theme.Tint : hover ? Theme.Hover : Theme.Workspace;
                using (var chip = Theme.Rounded(bounds, Theme.Scale(7, DeviceDpi)))
                using (var fill = new SolidBrush(background))
                using (var focus = new Pen(Theme.Alert))
                {
                    graphics.FillPath(fill, chip);
                    if (Focused) graphics.DrawPath(focus, chip);
                }
                Color ink = Checked ? Theme.Alert : hover && SystemInformation.HighContrast ? Theme.AccentInk : Theme.Ink;
                TextRenderer.DrawText(graphics, Text, Theme.Body, bounds, ink,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
            }
        }
    }

    internal sealed class CandidateRulesWindow : HanLinForm
    {
        internal CandidateRulesWindow(string directory) : base("候选偏好", new Size(650, 414))
        {
            var file = Path.Combine(directory, "hanlin_candidate_rules.tsv");
            var original = File.Exists(file) ? File.ReadAllText(file) : "";
            var layout = Theme.Layout(1, 30, 0, 40);
            layout.Controls.Add(Theme.Label("权重 −100 到 100，固定位置 1–9，0 为不固定。待重学的词重新组词后可恢复。"), 0, 0);
            var grid = Theme.Grid();
            grid.ReadOnly = false;
            grid.AllowUserToAddRows = grid.AllowUserToDeleteRows = true;
            grid.Columns.Add("code", "输入编码");
            grid.Columns.Add("word", "候选");
            grid.Columns.Add("weight", "权重");
            grid.Columns.Add("pin", "固定位置");
            grid.Columns.Add(new DataGridViewCheckBoxColumn { Name = "reset", HeaderText = "待重学" });
            grid.DefaultValuesNeeded += (sender, args) =>
            {
                args.Row.Cells["weight"].Value = "0";
                args.Row.Cells["pin"].Value = "0";
                args.Row.Cells["reset"].Value = false;
            };
            var otherLines = new List<string>();
            foreach (string line in original.Split(new[] {'\r', '\n'}, StringSplitOptions.RemoveEmptyEntries))
            {
                var columns = line.Split('\t');
                if (columns.Length < 4)
                {
                    otherLines.Add(line);
                    continue;
                }
                bool pending = columns[2] == "-1000" || (columns.Length >= 5 && columns[4] == "relearn");
                int index = grid.Rows.Add(columns[0], columns[1], pending ? "0" : columns[2], pending ? "0" : columns[3], pending);
                // A null tag marks a new rule. Keep extension columns on existing rules.
                grid.Rows[index].Tag = columns.Length > 4 && !pending ? "\t" + string.Join("\t", columns.Skip(4)) : "";
            }
            grid.CurrentCellDirtyStateChanged += (sender, args) =>
            {
                if (grid.IsCurrentCellDirty && grid.CurrentCell is DataGridViewCheckBoxCell)
                    grid.CommitEdit(DataGridViewDataErrorContexts.Commit);
            };
            grid.CellValueChanged += (sender, args) =>
            {
                if (args.RowIndex < 0) return;
                var cells = grid.Rows[args.RowIndex].Cells;
                if (args.ColumnIndex == 4 && true.Equals(cells["reset"].Value))
                {
                    cells["weight"].Value = "0";
                    cells["pin"].Value = "0";
                }
                else if (args.ColumnIndex == 2 || args.ColumnIndex == 3)
                {
                    int value;
                    if (int.TryParse(Convert.ToString(cells[args.ColumnIndex].Value), NumberStyles.Integer,
                            CultureInfo.InvariantCulture, out value) && value != 0)
                        cells["reset"].Value = false;
                }
            };
            layout.Controls.Add(grid, 0, 1);
            var footer = Theme.Layout(3, 0);
            footer.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 86);
            footer.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 86);
            var status = Theme.Label("", Theme.Small, Theme.Alert);
            footer.Controls.Add(status, 0, 0);
            var cancel = new InkButton("取消");
            cancel.Click += (sender, args) => Close();
            footer.Controls.Add(cancel, 1, 0);
            var save = new InkButton("保存", true);
            save.Click += (sender, args) =>
            {
                if (!grid.EndEdit()) return;
                var lines = new List<string>(otherLines);
                if (!CollectRules(grid, lines, status)) return;
                try
                {
                    using (new FileStream(Path.Combine(directory, ".hanlin-candidate-rules.lock"),
                        FileMode.OpenOrCreate, FileAccess.Write, FileShare.None))
                    {
                        if ((File.Exists(file) ? File.ReadAllText(file) : "") != original)
                        {
                            status.Text = "偏好已变动，请重开后编辑。";
                            return;
                        }
                        string temp = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
                        try
                        {
                            File.WriteAllLines(temp, lines, new System.Text.UTF8Encoding(false));
                            if (File.Exists(file)) File.Replace(temp, file, null);
                            else File.Move(temp, file);
                        }
                        finally { if (File.Exists(temp)) File.Delete(temp); }
                    }
                    Close();
                }
                catch (Exception error)
                {
                    if (!(error is IOException) && !(error is UnauthorizedAccessException)) throw;
                    status.Text = "无法保存候选偏好。";
                }
            };
            footer.Controls.Add(save, 2, 0);
            layout.Controls.Add(footer, 0, 2);
            Body.Controls.Add(layout);
        }

        internal static bool CollectRules(DataGridView grid, List<string> lines, Label status)
        {
            var keys = new HashSet<string>(StringComparer.Ordinal);
            var positions = new HashSet<string>(StringComparer.Ordinal);
            var invalid = new[] { '\t', '\r', '\n', '\0' };
            foreach (DataGridViewRow row in grid.Rows)
            {
                if (row.IsNewRow) continue;
                var fields = row.Cells.Cast<DataGridViewCell>().Select(cell => Convert.ToString(cell.Value).Trim()).ToArray();
                if (fields[2] == "") fields[2] = "0";
                if (fields[3] == "") fields[3] = "0";
                bool pending = true.Equals(row.Cells["reset"].Value);
                if (fields[0] == "" && fields[1] == "" && fields[2] == "0" && fields[3] == "0" && !pending)
                    continue;
                if (fields[0] == "" || fields[0].IndexOfAny(invalid) >= 0)
                    return Reject(grid, status, row.Cells[0], "请输入有效编码。");
                if (fields[1] == "" || fields[1].IndexOfAny(invalid) >= 0)
                    return Reject(grid, status, row.Cells[1], "请输入有效候选。");
                int weight, pin;
                if (!int.TryParse(fields[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out weight) ||
                    weight < -100 || weight > 100)
                    return Reject(grid, status, row.Cells[2], "权重范围为 −100 到 100。");
                if (!int.TryParse(fields[3], NumberStyles.Integer, CultureInfo.InvariantCulture, out pin) ||
                    pin < 0 || pin > 9)
                    return Reject(grid, status, row.Cells[3], "固定位置为 1 到 9，填 0 取消固定。");
                string key = fields[0] + "\t" + fields[1];
                if (!keys.Add(key))
                    return Reject(grid, status, row.Cells[1], "同一编码下已有该候选。");
                if (pending)
                    lines.Add(key + "\t0\t0\trelearn");
                else if (weight != 0 || pin != 0 || !string.IsNullOrEmpty((string)row.Tag))
                {
                    if (pin > 0 && !positions.Add(fields[0] + "\t" + pin))
                        return Reject(grid, status, row.Cells[3], "同一编码下该位置已被占用。");
                    lines.Add(key + "\t" + weight.ToString(CultureInfo.InvariantCulture) + "\t" +
                        pin.ToString(CultureInfo.InvariantCulture) + (string)row.Tag);
                }
                else if (row.Tag == null)
                    return Reject(grid, status, row.Cells[2], "请调整权重、设置固定位置或勾选待重学。");
            }
            return true;
        }

        private static bool Reject(DataGridView grid, Label status, DataGridViewCell cell, string reason)
        {
            grid.CurrentCell = cell;
            grid.Focus();
            status.Text = "第 " + (cell.RowIndex + 1) + " 行 · " + reason;
            return false;
        }
    }

    internal static class Notice
    {
        internal static bool Confirm(Form owner, string title, string text, string action)
        {
            return Display(owner, title, text, action, true) == DialogResult.OK;
        }

        internal static void Show(Form owner, string title, string text)
        {
            Display(owner, title, text, "关闭", false);
        }

        private static DialogResult Display(Form owner, string title, string text, string action, bool cancel)
        {
            var frame = owner is SettingsWindow || owner is SyncWindow ? FrameKind.Window : FrameKind.Dialog;
            using (var window = new HanLinForm(title, new Size(468, 255), frame) { ShowInTaskbar = false })
            {
                window.StartPosition = owner != null ? FormStartPosition.CenterParent : FormStartPosition.CenterScreen;
                var message = Theme.Label(text);
                message.AutoEllipsis = false;
                message.TextAlign = ContentAlignment.TopLeft;
                var viewport = new SettingsViewport(message, fitContentHeight: true, railName: "说明滚动条");
                var layout = Theme.Layout(1, 0, 44);
                layout.Controls.Add(viewport, 0, 0);
                var controls = new FlowLayoutPanel {
                    Dock = DockStyle.Fill, FlowDirection = FlowDirection.RightToLeft,
                    WrapContents = false, Margin = Padding.Empty
                };
                var ok = new InkButton(action, true) { DialogResult = DialogResult.OK, Size = new Size(88, 33), Dock = DockStyle.None };
                controls.Controls.Add(ok);
                InkButton defaultButton = ok;
                if (cancel)
                {
                    var no = new InkButton("取消") { DialogResult = DialogResult.Cancel, Size = new Size(88, 33), Dock = DockStyle.None };
                    controls.Controls.Add(no);
                    window.CancelButton = no;
                    defaultButton = no;
                }
                window.AcceptButton = defaultButton;
                window.Shown += (sender, args) => defaultButton.Focus();
                window.Load += (sender, args) =>
                {
                    var work = (owner == null ? Screen.FromControl(window) : Screen.FromControl(owner)).WorkingArea;
                    int inset = Theme.Scale(8, window.DeviceDpi);
                    work.Inflate(-inset, -inset);
                    window.Size = new Size(Math.Min(window.Width, work.Width), Math.Min(window.Height, work.Height));
                    var anchor = owner == null ? work : owner.Bounds;
                    int x = anchor.Left + (anchor.Width - window.Width) / 2;
                    int y = anchor.Top + (anchor.Height - window.Height) / 2;
                    window.Location = new Point(Math.Max(work.Left, Math.Min(x, work.Right - window.Width)),
                        Math.Max(work.Top, Math.Min(y, work.Bottom - window.Height)));
                };
                layout.Controls.Add(controls, 0, 1);
                window.Body.Controls.Add(layout);
                return window.ShowDialog(owner);
            }
        }
    }
}
