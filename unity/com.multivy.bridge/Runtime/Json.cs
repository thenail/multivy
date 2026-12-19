using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace Multivy
{
    /// A small JSON object writer; JsonUtility can't write ad hoc objects.
    public sealed class Json
    {
        readonly StringBuilder sb = new StringBuilder("{");
        bool first = true;

        Json Key(string k)
        {
            if (!first) sb.Append(',');
            first = false;
            sb.Append(Quote(k)).Append(':');
            return this;
        }

        public Json Add(string k, string v) { Key(k).sb.Append(Quote(v)); return this; }
        public Json Add(string k, bool v) { Key(k).sb.Append(v ? "true" : "false"); return this; }
        public Json Add(string k, long v) { Key(k).sb.Append(v.ToString(CultureInfo.InvariantCulture)); return this; }
        public Json Add(string k, float v) { Key(k).sb.Append(float.IsNaN(v) || float.IsInfinity(v) ? "null" : v.ToString("0.####", CultureInfo.InvariantCulture)); return this; }
        public Json Raw(string k, string raw) { Key(k).sb.Append(raw); return this; }
        public override string ToString() => sb + "}";

        public static string Array(IEnumerable<string> raw) => "[" + string.Join(",", raw) + "]";

        public static string Quote(string s)
        {
            var b = new StringBuilder("\"");
            foreach (var ch in s ?? "")
            {
                switch (ch)
                {
                    case '"': b.Append("\\\""); break;
                    case '\\': b.Append("\\\\"); break;
                    case '\n': b.Append("\\n"); break;
                    case '\r': b.Append("\\r"); break;
                    case '\t': b.Append("\\t"); break;
                    default:
                        if (ch < 0x20) b.Append("\\u").Append(((int)ch).ToString("x4"));
                        else b.Append(ch);
                        break;
                }
            }
            return b.Append('"').ToString();
        }
    }
}
