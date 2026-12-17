using System;
using System.Collections;
using System.Globalization;
using System.Linq;
using System.Text;

namespace Haste.Agent;

/// <summary>
/// Writes the lines of the recordings. Not with a library: MTGO may not have the version the agent was built with, and it has
/// already happened that for this the player saw no game at all.
/// </summary>
internal static class JsonText
{
    public static string Of(object? value) => value switch
    {
        null => "null",
        bool isTrue => isTrue ? "true" : "false",
        string text => Quote(text),
        IDictionary dictionary => $"{{{string.Join(",", dictionary.Keys.Cast<object>().Select(key => $"{Quote(key.ToString())}:{Of(dictionary[key])}"))}}}",
        IEnumerable items => $"[{string.Join(",", items.Cast<object?>().Select(Of))}]",
        sbyte or byte or short or ushort or int or uint or long or ulong or decimal => ((IFormattable)value).ToString(null, CultureInfo.InvariantCulture),
        double number when !double.IsNaN(number) && !double.IsInfinity(number) => number.ToString("R", CultureInfo.InvariantCulture),
        _ => Quote(value.ToString()),
    };

    private static string Quote(string? text)
    {
        StringBuilder quoted = new("\"");
        foreach (char letter in text ?? "")
        {
            if (letter is '"' or '\\')
                quoted.Append('\\').Append(letter);
            else if (letter < ' ')
                quoted.Append($"\\u{(int)letter:x4}");
            else
                quoted.Append(letter);
        }
        return quoted.Append('"').ToString();
    }
}
