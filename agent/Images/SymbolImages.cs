using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Shiny.Card.Converters;

namespace Haste.Agent.Images;

/// <summary>
/// Renders the mana symbols as MTGO draws them into the "symbols" folder next to the cards. Symbols use MTGO's own
/// encoding: "G" is green, "a" is ten, "#rg-" is red/green hybrid. Each file is named after its characters; see
/// <see cref="FileNameOf"/>.
/// </summary>
internal static class SymbolImages
{
    private const int Size = 64;
    private static readonly string[] Pairs = ["wu", "wb", "ub", "ur", "br", "bg", "rg", "rw", "gw", "gu"];
    private static readonly string[] HalfColors = ["w", "u", "b", "r", "g"];

    public static async Task DrawMissingAsync(string cardFolder)
    {
        string folder = Directory.CreateDirectory(Path.Combine(cardFolder, "symbols")).FullName;
        IEnumerable<string> symbols = "WUBRGCTQXp0123456789abcdefg".Select(letter => letter.ToString())
            .Concat(Pairs.SelectMany(pair => new[] { $"#{pair}-", $"#{pair}p" }))
            .Concat(HalfColors.SelectMany(color => new[] { $"#2{color}-", $"#{color}p-", $"#c{color}-" }));
        SymbolConverter symbolConverter = new();
        foreach (string symbol in symbols)
        {
            string path = Path.Combine(folder, FileNameOf(symbol));
            if (File.Exists(path))
                continue;
            await Dispatcher.Yield(DispatcherPriority.Background);
            if (symbolConverter.Convert(symbol, typeof(Brush), null, null) is ImageBrush { ImageSource: BitmapSource bitmapSource })
            {
                CardImages.Save(bitmapSource, path);
            }
        }
    }

    // File names are case-insensitive on Windows and cannot tell "B" from "b", so the name is the number formed by the
    // character codes: 71.png is "G".
    private static string FileNameOf(string symbol) => $"{symbol.Aggregate(0, (number, letter) => (number << 8) | letter)}.png";

    // MTGO's default converter only renders small images; this one renders at Size.
    private sealed class SymbolConverter() : ManaCostImageConverter(Size);
}
