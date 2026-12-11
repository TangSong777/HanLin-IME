using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace HanLin.Tools
{
    internal sealed class UiPreferences
    {
        internal const string FileName = "hanlin-ui.ini";
        internal int FontPixels = 16;
        internal bool Animations = true;
        internal int StatsDays = 14;

        internal static UiPreferences Read(string directory)
        {
            string path = Path.Combine(directory, FileName);
            int size = GetPrivateProfileInt("UI", "FontPixels", 16, path);
            int days = GetPrivateProfileInt("UI", "StatsDays", 14, path);
            return new UiPreferences {
                FontPixels = Math.Max(12, Math.Min(28, size)),
                Animations = GetPrivateProfileInt("UI", "Animations", 1, path) != 0,
                StatsDays = days == 7 || days == 30 ? days : 14
            };
        }

        internal byte[] Encode()
        {
            return Encoding.ASCII.GetBytes("[UI]\r\nFontPixels=" + FontPixels +
                "\r\nAnimations=" + (Animations ? "1" : "0") + "\r\nStatsDays=" + StatsDays + "\r\n");
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, EntryPoint = "GetPrivateProfileIntW")]
        private static extern int GetPrivateProfileInt(string section, string key, int fallback, string path);
    }
}
