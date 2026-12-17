using System;
using System.Collections.Generic;
using System.Linq;
using Haste.Protocol;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Collection;
using WotC.MtGO.Client.Model.Play;
using WotC.MtGO.Client.Model.Play.Enums;
using WotC.MTGO.Common;

namespace Haste.Agent;

/// <summary>The player's deck between two games of a match: what is in it, and the change the player wants.</summary>
internal static class SideboardDeck
{
    /// <summary>With no cards when it is not the time for it, or when MTGO does not have the deck yet.</summary>
    public static SideboardingT Read(IMatch match)
    {
        SideboardingT sideboarding = new() { Cards = [] };
        if (!IsOpen(match) || match.DeckForSideboarding is not IDeck deck)
            return sideboarding;

        Dictionary<int, int> mainCounts = CountsIn(deck, DeckRegion.MainDeck);
        Dictionary<int, int> sideboardCounts = CountsIn(deck, DeckRegion.Sideboard);
        sideboarding.Cards = deck.GetRegionCards(DeckRegion.MainDeck).Concat(deck.GetRegionCards(DeckRegion.Sideboard))
            .GroupBy(pair => pair.CatalogId)
            .Select(sameCard => sameCard.First().CardDefinition)
            .OrderBy(card => card.Types.ToString().Contains("Land"))
            .ThenBy(card => card.CombinedConvertedManaCost)
            .ThenBy(card => card.Name)
            .Select(card => new DeckCardT
            {
                CatalogId = card.Id,
                Name = card.Name,
                MainCount = CountOf(mainCounts, card.Id),
                SideboardCount = CountOf(sideboardCounts, card.Id),
            })
            .ToList();
        sideboarding.MinimumMain = deck.Format?.MinimumDeckSize ?? 0;
        // In a limited format all the cards that are not played are in the sideboard.
        sideboarding.MaximumSideboard = deck.Format?.Type == PlayFormatType.Constructed ? deck.Format.MaximumSideboardSize : int.MaxValue;
        sideboarding.SecondsLeft = MtgoPlay.SecondsUntil(match.SideboardingEnds);
        sideboarding.IsSubmitted = match.Status.HasFlag(MatchStatuses.DeckSubmitted) || match.Status.HasFlag(MatchStatuses.DeckAccepted);
        return sideboarding;
    }

    /// <summary>Null when MTGO took the deck, or why it was not sent.</summary>
    public static string? Submit(IMatch match, List<int> mainDeckIds)
    {
        if (!IsOpen(match) || match.DeckForSideboarding is null)
            return "It is not the time to change the deck";

        // On a copy, as MTGO's own window does: the original stays what the server knows.
        IDeck deck = match.DeckForSideboarding.Clone();
        Dictionary<int, int> wantedCounts = mainDeckIds.GroupBy(catalogId => catalogId).ToDictionary(same => same.Key, same => same.Count());
        Dictionary<int, int> mainCounts = CountsIn(deck, DeckRegion.MainDeck);
        foreach (int catalogId in mainCounts.Keys.Union(wantedCounts.Keys).ToList())
        {
            int change = CountOf(wantedCounts, catalogId) - CountOf(mainCounts, catalogId);
            if (change > 0)
                Move(deck, catalogId, change, DeckRegion.Sideboard, DeckRegion.MainDeck);
            else if (change < 0)
                Move(deck, catalogId, -change, DeckRegion.MainDeck, DeckRegion.Sideboard);
        }

        // No card may appear or get lost on the way.
        Dictionary<int, int> countsBefore = CountsIn(match.DeckForSideboarding, DeckRegion.MainDeck, DeckRegion.Sideboard);
        if (!AreSame(CountsIn(deck, DeckRegion.MainDeck), wantedCounts)
            || !AreSame(CountsIn(deck, DeckRegion.MainDeck, DeckRegion.Sideboard), countsBefore))
            return "These are not the cards of the deck";

        bool isLegal = deck.Format is not IPlayFormat format
            || (format.Type == PlayFormatType.Constructed
                ? format.CheckDeckLegality(deck, ignoreBannedRestrictedErrors: true)
                : mainDeckIds.Count >= format.MinimumDeckSize);
        if (!isLegal)
            return "MTGO does not allow this deck in this format";

        return MtgoPlay.SubmitDeck(match, deck) ? null : "MTGO did not take the deck";
    }

    public static bool IsOpen(IMatch match) =>
        match.Status.HasFlag(MatchStatuses.Joined) && match.Status.HasFlag(MatchStatuses.Sideboarding);

    // The same card can be there more than once, with different marks.
    private static void Move(IDeck deck, int catalogId, int count, DeckRegion source, DeckRegion destination)
    {
        foreach (ICardQuantityPair pair in deck.GetRegionCards(source).Where(pair => pair.CatalogId == catalogId).ToList())
        {
            ICardQuantityPair moved = pair.Clone();
            moved.Quantity = Math.Min(count, pair.Quantity);
            count -= moved.Quantity;
            if (moved.Quantity > 0)
                deck.AddCardsToRegion(destination, deck.RemoveCardsFromRegion(source, [moved]).ToList());
        }
    }

    private static Dictionary<int, int> CountsIn(IDeck deck, params DeckRegion[] regions) =>
        regions.SelectMany(region => deck.GetRegionCards(region))
            .Where(pair => pair.Quantity > 0)
            .GroupBy(pair => pair.CatalogId)
            .ToDictionary(sameCard => sameCard.Key, sameCard => sameCard.Sum(pair => pair.Quantity));

    private static int CountOf(Dictionary<int, int> counts, int catalogId) => counts.TryGetValue(catalogId, out int count) ? count : 0;

    private static bool AreSame(Dictionary<int, int> counts, Dictionary<int, int> otherCounts) =>
        counts.Count == otherCounts.Count && counts.All(entry => CountOf(otherCounts, entry.Key) == entry.Value);
}
