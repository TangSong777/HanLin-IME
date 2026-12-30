using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Windows.Forms;

namespace HanLin.Tools
{
    internal sealed class CandidateRulesWindow : HanLinForm
    {
        private readonly string file;
        private readonly string original;
        private readonly List<string> otherLines = new List<string>();
        private readonly Label status = Theme.Label("", Theme.Small, Theme.Alert);
        private readonly DataGridView grid = Theme.Grid();
        private readonly InkField search = Theme.Field("查找候选或编码");
        private readonly InkButton previous = new InkButton("上一个");
        private readonly InkButton next = new InkButton("下一个");
        private readonly InkButton clear = new InkButton("清空") { AccessibleName = "清空搜索词" };
        private readonly InkButton save = new InkButton("保存", true);
        private readonly Label matchCount = Theme.Label("", Theme.Small, Theme.Muted);
        private readonly List<int> matches = new List<int>();

        internal CandidateRulesWindow(string directory) : base("候选偏好", new Size(680, 460))
        {
            file = Path.Combine(directory, "hanlin_candidate_rules.tsv");
            original = File.Exists(file) ? File.ReadAllText(file) : "";
            var layout = Theme.Layout(1, 41, 30, 0, 40);
            layout.Controls.Add(CreateSearchBar(), 0, 0);
            layout.Controls.Add(Theme.Label("权重 −100 到 100，固定位置 1–9，0 为不固定。待重学的词重新组词后可恢复。", Theme.Small, Theme.Muted), 0, 1);
            Tips.AddGrid(grid);
            grid.Margin = new Padding(0, 0, 0, 10);
            grid.AccessibleName = "候选偏好列表";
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
            LoadRows();
            grid.SortCompare += CompareNumbers;
            grid.RowsAdded += (sender, args) => RefreshMatches(false);
            grid.RowsRemoved += (sender, args) => RefreshMatches(false);
            grid.Sorted += (sender, args) => RefreshMatches(false);
            grid.CurrentCellChanged += (sender, args) => ShowMatchCount();
            search.TextChanged += (sender, args) => RefreshMatches(true);
            RefreshMatches(false);
            grid.CurrentCellDirtyStateChanged += (sender, args) =>
            {
                if (grid.IsCurrentCellDirty && grid.CurrentCell is DataGridViewCheckBoxCell)
                    grid.CommitEdit(DataGridViewDataErrorContexts.Commit);
            };
            grid.CellValueChanged += (sender, args) =>
            {
                if (args.RowIndex < 0) return;
                if (args.ColumnIndex == 0 || args.ColumnIndex == 1)
                {
                    RefreshMatches(false);
                    return;
                }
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
            layout.Controls.Add(grid, 0, 2);
            var footer = Theme.Layout(3, 0);
            footer.ColumnStyles[1] = new ColumnStyle(SizeType.Absolute, 86);
            footer.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 86);
            footer.Controls.Add(status, 0, 0);
            var cancel = new InkButton("取消");
            cancel.Click += (sender, args) => Close();
            footer.Controls.Add(cancel, 1, 0);
            Tips.Add(save, "保存候选偏好 (Ctrl+S)");
            save.Click += (sender, args) => SaveRules();
            footer.Controls.Add(save, 2, 0);
            layout.Controls.Add(footer, 0, 3);
            Body.Controls.Add(layout);
        }

        private void LoadRows()
        {
            var rows = new List<DataGridViewRow>();
            foreach (string line in original.Split(new[] {'\r', '\n'}, StringSplitOptions.RemoveEmptyEntries))
            {
                var columns = line.Split('\t');
                if (columns.Length < 4)
                {
                    otherLines.Add(line);
                    continue;
                }
                bool pending = columns[2] == "-1000" || (columns.Length >= 5 && columns[4] == "relearn");
                var row = (DataGridViewRow)grid.RowTemplate.Clone();
                row.CreateCells(grid, columns[0], columns[1], pending ? "0" : columns[2], pending ? "0" : columns[3], pending);
                // A null tag marks a new rule. Keep extension columns on existing rules.
                row.Tag = columns.Length > 4 && !pending ? "\t" + string.Join("\t", columns.Skip(4)) : "";
                rows.Add(row);
            }
            if (rows.Count > 0) grid.Rows.AddRange(rows.ToArray());
        }

        private static void CompareNumbers(object sender, DataGridViewSortCompareEventArgs args)
        {
            if (args.Column.Name != "weight" && args.Column.Name != "pin") return;
            int left, right;
            int.TryParse(Convert.ToString(args.CellValue1), NumberStyles.Integer, CultureInfo.InvariantCulture, out left);
            int.TryParse(Convert.ToString(args.CellValue2), NumberStyles.Integer, CultureInfo.InvariantCulture, out right);
            args.SortResult = left.CompareTo(right);
            args.Handled = true;
        }

        private void SaveRules()
        {
            if (!grid.EndEdit()) return;
            var lines = new List<string>(otherLines);
            if (!CollectRules(grid, lines, status)) return;
            try
            {
                using (new FileStream(Path.Combine(Path.GetDirectoryName(file), ".hanlin-candidate-rules.lock"),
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
        }

        private TableLayoutPanel CreateSearchBar()
        {
            var bar = Theme.Layout(6, 0);
            bar.ColumnStyles[0] = new ColumnStyle(SizeType.Absolute, 112);
            bar.ColumnStyles[1] = new ColumnStyle(SizeType.Percent, 100);
            bar.ColumnStyles[2] = new ColumnStyle(SizeType.Absolute, 100);
            bar.ColumnStyles[3] = new ColumnStyle(SizeType.Absolute, 76);
            bar.ColumnStyles[4] = new ColumnStyle(SizeType.Absolute, 76);
            bar.ColumnStyles[5] = new ColumnStyle(SizeType.Absolute, 62);
            bar.Controls.Add(Theme.Label("查找候选或编码", Theme.Small, Theme.Muted), 0, 0);
            bar.Controls.Add(search, 1, 0);
            matchCount.TextAlign = ContentAlignment.MiddleCenter;
            bar.Controls.Add(matchCount, 2, 0);
            bar.Controls.Add(previous, 3, 0);
            bar.Controls.Add(next, 4, 0);
            bar.Controls.Add(clear, 5, 0);
            Tips.Add(previous, "上一个匹配项 (Shift+F3)");
            Tips.Add(next, "下一个匹配项 (F3)");
            Tips.Add(clear, "清空搜索词 (Esc)");
            previous.Click += (sender, args) => MoveMatch(true);
            next.Click += (sender, args) => MoveMatch(false);
            clear.Click += (sender, args) => ClearSearch();
            return bar;
        }

        private void ClearSearch()
        {
            search.Text = "";
            search.Focus();
        }

        // 只定位匹配项，保留全部待保存行和原来的顺序。
        private void RefreshMatches(bool selectFirst)
        {
            string query = search.Text.Trim();
            clear.Enabled = search.Text.Length > 0;
            matches.Clear();
            if (query.Length > 0)
            {
                foreach (DataGridViewRow row in grid.Rows)
                {
                    if (row.IsNewRow) continue;
                    if (Convert.ToString(row.Cells[0].Value).IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0 ||
                        Convert.ToString(row.Cells[1].Value).IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0)
                        matches.Add(row.Index);
                }
            }
            previous.Enabled = next.Enabled = matches.Count > 0;
            if (selectFirst && matches.Count > 0) grid.CurrentCell = grid[1, matches[0]];
            ShowMatchCount();
        }

        private void ShowMatchCount()
        {
            if (matches.Count == 0)
            {
                matchCount.Text = search.Text.Trim().Length == 0 ? "" : "无匹配";
                return;
            }
            int index = matches.BinarySearch(grid.CurrentCellAddress.Y);
            matchCount.Text = index < 0 ? "共 " + matches.Count + " 项" : (index + 1) + " / " + matches.Count;
        }

        private void MoveMatch(bool backwards)
        {
            if (!grid.EndEdit() || matches.Count == 0) return;
            int index = matches.BinarySearch(grid.CurrentCellAddress.Y);
            // 当前行不匹配时，从这行前后最近的一项继续。
            if (index < 0)
                index = backwards ? ~index - 1 : ~index;
            else
                index += backwards ? -1 : 1;
            if (index < 0) index = matches.Count - 1;
            if (index == matches.Count) index = 0;
            grid.CurrentCell = grid[1, matches[index]];
        }

        protected override bool ProcessCmdKey(ref Message message, Keys keys)
        {
            if (keys == Keys.Escape && grid.IsCurrentCellInEditMode)
            {
                if (grid.CancelEdit()) grid.EndEdit();
            }
            else if (keys == Keys.Escape && search.Text.Length > 0)
                ClearSearch();
            else if (keys == (Keys.Control | Keys.S))
                save.PerformClick();
            else if (keys == (Keys.Control | Keys.F))
            {
                search.Focus();
                search.SelectAll();
            }
            else if (keys == Keys.F3 || keys == (Keys.Shift | Keys.F3))
                MoveMatch(keys == (Keys.Shift | Keys.F3));
            else if (search.ContainsFocus && (keys == Keys.Down || keys == Keys.Up))
                MoveMatch(keys == Keys.Up);
            else if (search.ContainsFocus && keys == Keys.Enter)
            {
                if (matches.Count > 0)
                {
                    int row = grid.CurrentCellAddress.Y;
                    grid.CurrentCell = grid[2, matches.BinarySearch(row) >= 0 ? row : matches[0]];
                    grid.Focus();
                    grid.BeginEdit(true);
                }
            }
            else
                return base.ProcessCmdKey(ref message, keys);
            return true;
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
}
