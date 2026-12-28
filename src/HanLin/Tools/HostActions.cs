using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Text;
using System.Web.Script.Serialization;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace HanLin.Tools
{
    internal sealed class HostActions
    {
        internal const string SchemaPatch = "wanxiang.custom.yaml";
        internal readonly string DirectoryPath, Shared, Preset;
        internal readonly WordStore Words;
        private readonly string executable;
        internal string Executable { get { return executable; } }
        private readonly bool noTray;
        private readonly bool liveProfile;

        internal HostActions(string userData, string sharedData, string install, bool noTray = false)
        {
            this.noTray = noTray;
            var current = Registry.GetValue(@"HKEY_CURRENT_USER\Software\HanLin", "UserDataDir", null) as string;
            if (string.IsNullOrWhiteSpace(current))
                current = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "HanLin");
            DirectoryPath = Path.GetFullPath(Environment.ExpandEnvironmentVariables(userData ?? current));
            liveProfile = string.Equals(DirectoryPath.TrimEnd(Path.DirectorySeparatorChar),
                Path.GetFullPath(Environment.ExpandEnvironmentVariables(current)).TrimEnd(Path.DirectorySeparatorChar),
                StringComparison.OrdinalIgnoreCase);
            string runtime = Path.Combine(install, "RuntimeData");
            Shared = Path.GetFullPath(sharedData ?? (Directory.Exists(runtime) ? runtime : Path.Combine(install, "data")));
            Preset = Path.Combine(Shared, "preset");
            executable = Path.Combine(install, "HanLinHost.exe");
            Words = new WordStore(DirectoryPath);
        }

        internal Task<Tuple<int, string>> CloudSyncJob { get; private set; }
        internal string CloudSyncOperation { get; private set; }

        internal void StartCloudSync(string operation, string server, string code)
        {
            if (CloudSyncJob != null && !CloudSyncJob.IsCompleted) return;
            CloudSyncOperation = operation;
            CloudSyncJob = Task.Run(() => CloudSync(operation, server, Environment.MachineName, code));
        }

        internal void WaitForCloudSync()
        {
            if (CloudSyncJob == null) return;
            try { CloudSyncJob.GetAwaiter().GetResult(); }
            catch (Exception) { /* The sync window reports failures while open. */ }
        }

        internal Dictionary<string, object> ReadCloudSyncState()
        {
            try
            {
                var path = Path.Combine(DirectoryPath, ".hanlin-sync.json");
                return new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(File.ReadAllText(path));
            }
            catch (Exception error)
            {
                if (error is IOException || error is UnauthorizedAccessException ||
                    error is ArgumentException || error is InvalidOperationException) return null;
                throw;
            }
        }

        private string AutoSyncFlag { get { return Path.Combine(DirectoryPath, ".hanlin-auto-sync-off"); } }

        internal bool AutoSyncEnabled { get { return !File.Exists(AutoSyncFlag); } }
        private string AutoLexiconFlag { get { return Path.Combine(DirectoryPath, ".hanlin-wanxiang-auto-off"); } }
        internal bool AutoLexiconEnabled { get { return !File.Exists(AutoLexiconFlag); } }
        internal string LexiconStatus()
        {
            try
            {
                var checkedPath = Path.Combine(DirectoryPath, ".hanlin-wanxiang-checked");
                var attemptedPath = Path.Combine(DirectoryPath, ".hanlin-wanxiang-attempt");
                if (File.GetLastWriteTimeUtc(attemptedPath) > File.GetLastWriteTimeUtc(checkedPath) &&
                    File.Exists(attemptedPath) && new FileInfo(attemptedPath).Length > 0)
                    return "最近更新未完成。点击检查并更新以重试并查看详情。";
                return File.Exists(checkedPath) ? File.ReadAllText(checkedPath).Trim() : "等待检查官方版本。";
            }
            catch (IOException) { return "等待检查官方版本。"; }
            catch (UnauthorizedAccessException) { return "无法读取本地更新状态。"; }
        }

        internal UiPreferences ReadUiPreferences() { return UiPreferences.Read(DirectoryPath); }

        internal void SaveUiPreferences(UiPreferences initial, UiPreferences draft, bool initialAutoSync, bool autoSync,
                                        bool initialAutoLexicon, bool autoLexicon)
        {
            Words.Locked(() =>
            {
                // Merge only fields edited in this dialog with the latest on-disk values.
                var current = ReadUiPreferences();
                if (draft.FontPixels != initial.FontPixels) current.FontPixels = draft.FontPixels;
                if (draft.Animations != initial.Animations) current.Animations = draft.Animations;
                if (draft.StatsDays != initial.StatsDays) current.StatsDays = draft.StatsDays;
                string path = Path.Combine(DirectoryPath, UiPreferences.FileName);
                byte[] before = File.Exists(path) ? File.ReadAllBytes(path) : null;
                byte[] after = current.Encode();
                bool changed = before == null || !before.SequenceEqual(after);
                if (changed) WordStore.Write(path, after);
                var previousAutoSync = AutoSyncEnabled;
                try
                {
                    if (autoSync != initialAutoSync && autoSync != previousAutoSync) SetAutoSync(autoSync);
                    if (autoLexicon != initialAutoLexicon && autoLexicon != AutoLexiconEnabled)
                        SetAutomaticFlag(AutoLexiconFlag, autoLexicon);
                }
                catch (Exception failure)
                {
                    try
                    {
                        if (previousAutoSync != AutoSyncEnabled) SetAutoSync(previousAutoSync);
                        if (changed)
                        {
                            if (before == null) File.Delete(path);
                            else WordStore.Write(path, before);
                        }
                    }
                    catch (Exception rollback)
                    {
                        throw new IOException("设置保存失败，恢复也未完成。" + rollback.Message, failure);
                    }
                    throw;
                }
                Theme.AnimationsEnabled = current.Animations;
                return true;
            });
            if (liveProfile)
            {
                var window = FindWindow("HanLinEngineHost", null);
                if (window != IntPtr.Zero) PostMessage(window, 0x8003, IntPtr.Zero, IntPtr.Zero);
            }
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr FindWindow(string className, string title);

        [DllImport("user32.dll")]
        private static extern bool PostMessage(IntPtr window, uint message, IntPtr word, IntPtr data);

        internal void SetAutoSync(bool enabled) { SetAutomaticFlag(AutoSyncFlag, enabled); }

        private void SetAutomaticFlag(string path, bool enabled)
        {
            if (enabled) File.Delete(path);
            else
            {
                Directory.CreateDirectory(DirectoryPath);
                using (File.Open(path, FileMode.OpenOrCreate, FileAccess.Write)) { }
            }
        }

        private Tuple<int, string> CloudSync(string action, string server, string name, string code)
        {
            string script = Path.Combine(Path.GetDirectoryName(executable), "Sync-HanLin.ps1");
            if (!File.Exists(script)) throw new FileNotFoundException("安装目录里缺少云同步脚本，请重新安装。");
            var args = new List<string> { "-NoLogo", "-NoProfile", "-NonInteractive", "-File", script,
                action, "-UserData", DirectoryPath, "-HostPath", executable, "-SharedData", Shared,
                "-Server", server, "-DeviceName", name };
            if (code != null) args.Add("-PairFromStdin");
            if (action == "sync" || action == "update-lexicon")
            {
                args.Add("-Live");
                if (!noTray) args.Add("-ResumeTray");
            }
            string pwsh = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
                "PowerShell", "7", "pwsh.exe");
            if (!File.Exists(pwsh)) pwsh = "pwsh.exe";
            using (var process = Process.Start(new ProcessStartInfo(pwsh, string.Join(" ", args.Select(Quote))) {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true,
                RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
                WorkingDirectory = Path.GetDirectoryName(script)
            }))
            {
                var stdout = process.StandardOutput.ReadToEndAsync();
                var stderr = process.StandardError.ReadToEndAsync();
                if (code != null) process.StandardInput.WriteLine(code);
                process.StandardInput.Close();
                process.WaitForExit();
                var text = (stdout.Result + stderr.Result).Trim();
                return Tuple.Create(process.ExitCode, text);
            }
        }

        internal TypingStats Stats() { return TypingStats.Read(Path.Combine(DirectoryPath, "stats.log"), DateTime.Today); }

        internal Task<Tuple<int, string>> UpdateLexicon()
        {
            return Task.Run(() => CloudSync("update-lexicon", "https://github.com", Environment.MachineName, null));
        }

        internal void Stop()
        {
            if (RunHost("--stop") != 0) throw new InvalidOperationException("寒淋服务尚未退出。");
        }

        internal string Deploy(string revision)
        {
            return Words.Locked(() =>
            {
                var snapshot = Words.CheckedRead(revision);
                var updates = new List<KeyValuePair<string, byte[]>>();
                var lines = WordStore.Normalize(snapshot.Lines);
                if (!lines.SequenceEqual(snapshot.Lines)) updates.Add(Update("custom_phrase.txt", WordStore.EncodeLines(lines)));
                updates.Add(Update("mixed_tokens.dict.yaml", WordStore.MixedDictionary(lines)));

                if (!liveProfile) return DeployFiles(updates, lines);
                using (var maintenance = new EventWaitHandle(false, EventResetMode.ManualReset, @"Local\HanLinMaintenance"))
                    return DeployFiles(updates, lines);
            });
        }

        private string DeployFiles(List<KeyValuePair<string, byte[]>> updates, string[] lines)
        {
            if (liveProfile) Stop();
            var backups = Path.Combine(DirectoryPath, "hanlin-word-backups",
                DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N").Substring(0, 6));
            var written = new List<FileChange>();
            bool built = false;
            try
            {
                foreach (var update in updates)
                {
                    var target = Path.Combine(DirectoryPath, update.Key);
                    var before = File.Exists(target) ? File.ReadAllBytes(target) : null;
                    if (before != null && before.SequenceEqual(update.Value)) continue;
                    if (before != null) WordStore.Write(Path.Combine(backups, update.Key), before);
                    WordStore.Write(target, update.Value);
                    written.Add(new FileChange(target, before));
                }
                Compile();
                built = true;
                var schema = Path.Combine(DirectoryPath, "build", "wanxiang.schema.yaml");
                if (!File.Exists(schema) || !File.ReadAllText(schema, WordStore.Utf8)
                    .Contains("lua_translator@*custom_phrase_case@custom_phrase_complete"))
                    throw new InvalidOperationException("编译后的方案没有加载词条配置。");
                var count = WordStore.Rows(lines).Select(row => row.Key).Distinct(StringComparer.Ordinal).Count();
                return "已部署 " + count + " 条词条。";
            }
            catch (Exception failure)
            {
                var rollbackErrors = new List<string>();
                for (int index = written.Count - 1; index >= 0; index--)
                {
                    try { written[index].Restore(); }
                    catch (Exception rollback) { rollbackErrors.Add(rollback.Message); }
                }
                if (built)
                {
                    try { Compile(); }
                    catch (Exception rebuild) { rollbackErrors.Add(rebuild.Message); }
                }
                if (rollbackErrors.Count != 0)
                    throw new InvalidOperationException(failure.Message + " 恢复失败。备份目录 " + backups
                        + "。 " + string.Join(" ", rollbackErrors), failure);
                throw;
            }
            finally
            {
                if (liveProfile)
                {
                    var arguments = new List<string> { "--user-data", DirectoryPath, "--shared-data", Shared };
                    if (noTray) arguments.Add("--no-tray");
                    LaunchHost(arguments.ToArray()).Dispose();
                }
            }
        }

        private void Compile()
        {
            if (!liveProfile)
            {
                var isolated = RunHost("--deploy-sync-profile", DirectoryPath, "--shared-data", Shared);
                if (isolated != 0) throw new InvalidOperationException("独立词库编译失败，退出码 " + isolated + "。");
                return;
            }
            var result = RunHost("--deploy", "--user-data", DirectoryPath, "--shared-data", Shared);
            if (result == 3)
            {
                Thread.Sleep(300);
                Stop();
                result = RunHost("--deploy", "--user-data", DirectoryPath, "--shared-data", Shared);
            }
            if (result != 0) throw new InvalidOperationException("词库编译失败，退出码 " + result + "。");
        }

        private static KeyValuePair<string, byte[]> Update(string relative, byte[] bytes)
        {
            return new KeyValuePair<string, byte[]>(relative, bytes);
        }

        private sealed class FileChange
        {
            private readonly string path;
            private readonly byte[] before;

            internal FileChange(string target, byte[] content) { path = target; before = content; }
            internal void Restore()
            {
                if (before == null) File.Delete(path);
                else WordStore.Write(path, before);
            }
        }

        internal string SchemaName()
        {
            string id = SchemaId();
            if (string.IsNullOrEmpty(id)) return "未知方案";
            foreach (string folder in new[] { Path.Combine(DirectoryPath, "build"), DirectoryPath,
                Path.Combine(Shared, "build"), Shared, Preset })
            {
                string file = Path.Combine(folder, id + ".schema.yaml");
                if (!File.Exists(file)) continue;
                string name = ReadSchemaName(File.ReadAllLines(file, WordStore.Utf8));
                if (!string.IsNullOrEmpty(name)) return name;
            }
            return id;
        }

        private string SchemaId()
        {
            foreach (string file in new[] { Path.Combine(DirectoryPath, "default.custom.yaml"),
                Path.Combine(Shared, "default.yaml") })
            {
                if (!File.Exists(file)) continue;
                foreach (string line in File.ReadAllLines(file, WordStore.Utf8))
                {
                    Match match = Regex.Match(line, @"^\s*-\s*schema\s*:\s*([A-Za-z0-9_.-]+)");
                    if (match.Success) return match.Groups[1].Value;
                }
            }
            return null;
        }

        private static string ReadSchemaName(string[] lines)
        {
            // 方案名在 schema: 块里（缩进两格），编译后的 build 文件还可能加顶层字段，
            // 所以先找 schema: 块内的 name，再退回顶层 name。
            bool inside = false;
            foreach (string line in lines)
            {
                if (Regex.IsMatch(line, @"^schema\s*:\s*$")) { inside = true; continue; }
                if (inside && line.Length != 0 && !char.IsWhiteSpace(line[0])) inside = false;
                if (!inside) continue;
                Match nested = Regex.Match(line, @"^\s+name\s*:\s*(.+)$");
                if (nested.Success) return CleanScalar(nested.Groups[1].Value);
            }
            foreach (string line in lines)
            {
                Match match = Regex.Match(line, @"^name\s*:\s*(.+)$");
                if (match.Success) return CleanScalar(match.Groups[1].Value);
            }
            return null;
        }

        private static string CleanScalar(string raw)
        {
            string value = raw.Trim();
            if (value.Length >= 2 && (value[0] == '"' || value[0] == '\'') && value[value.Length - 1] == value[0])
                value = value.Substring(1, value.Length - 2).Trim();
            int comment = value.IndexOf(" #", StringComparison.Ordinal);
            if (comment > 0) value = value.Substring(0, comment).Trim();
            return value.Length == 0 ? null : value;
        }

        private int RunHost(params string[] args)
        {
            using (var process = LaunchHost(args))
            {
                if (!process.WaitForExit(300000))
                {
                    process.Kill();
                    process.WaitForExit();
                    throw new TimeoutException("寒淋部署超时。");
                }
                return process.ExitCode;
            }
        }

        private Process LaunchHost(params string[] args)
        {
            return Process.Start(new ProcessStartInfo(executable, string.Join(" ", args.Select(Quote))) {
                UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(executable)
            });
        }

        private static string Quote(string argument)
        {
            return "\"" + Regex.Replace(argument, "(\\\\*)(\"|$)", match =>
                match.Groups[1].Value + match.Groups[1].Value +
                (match.Groups[2].Value.Length == 0 ? "" : "\\\"")) + "\"";
        }
    }
}
