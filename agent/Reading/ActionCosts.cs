using System;
using System.Linq;
using System.Text.RegularExpressions;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Reading;

/// <summary>
/// Computes the mana cost of an action. MTGO does not expose it: for a spell it comes from the card, for an ability from
/// the ability text. When the real cost may be lower than the printed one, the result is empty so the client never hides
/// something playable.
/// </summary>
internal static class ActionCosts
{
    private static readonly string[] CheaperForOthers = ["less to cast", "less to activate", "rather than pay", "without paying"];
    private static readonly string[] CheaperForItself =
        [.. CheaperForOthers, "affinity for", "convoke", "delve", "improvise", "assist", "undaunted"];
    private static readonly Regex Symbols = new("{([^{}]+)}", RegexOptions.Compiled);
    private static readonly Regex Flashback = new("Flashback {([^{}]+)}", RegexOptions.Compiled | RegexOptions.IgnoreCase);

    public static bool CanMakeOthersCheaper(IGameCard gameCard) => HasAny(gameCard.RulesText, CheaperForOthers);

    public static string ManaCostOf(ICardAction cardAction)
    {
        string name = cardAction.Name ?? "";
        IGameCard? gameCard = cardAction.Card;
        if (gameCard is null || HasAny(gameCard.RulesText, CheaperForItself))
            return "";
        if (name == "Cast")
        {
            return gameCard.Zone?.CardZone switch
            {
                CardZone.Hand or CardZone.LocalExileCanBePlayed when gameCard.Definition?.IsSplitCard != true => gameCard.ManaCost ?? "",
                CardZone.Graveyard => Flashback.Match(gameCard.RulesText ?? "").Groups[1].Value,
                _ => "",
            };
        }
        if (name.StartsWith("When", StringComparison.Ordinal) || name.StartsWith("At ", StringComparison.Ordinal))
            return ""; // Triggered ability: any cost in its text is asked for later.

        // Examples: "{1}, {T}: Add {W}." or "Forestcycling {1}".
        return string.Concat(Symbols.Matches(name.Split(':')[0]).Cast<Match>()
            .Select(match => match.Groups[1].Value)
            .Where(symbol => symbol is not ("T" or "Q" or "E")));
    }

    private static bool HasAny(string? rulesText, string[] phrases) =>
        rulesText is not null && phrases.Any(phrase => rulesText.IndexOf(phrase, StringComparison.OrdinalIgnoreCase) >= 0);
}
