using System;
using System.Collections.Generic;
using System.Linq;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>Test replacement for agent/MtgoPlay.cs, which needs a running MTGO.</summary>
internal static class MtgoPlay
{
    public static Dictionary<ITargetSet, ITargetSet> Copies { get; } = [];
    public static List<int> ModeWeights { get; set; } = [];
    public static IDeck? SubmittedDeck { get; private set; }
    public static int WishedCatalogId { get; private set; }

    public static ITargetSet CopyOf(ITargetSet targetSet) => Copies[targetSet];

    public static List<int> ModeWeightsOf(ICardAction cardAction) => ModeWeights;

    public static (string Name, int CatalogId) CardOf(CardSelectorChoice cardSelectorChoice) =>
        ($"Dungeon {cardSelectorChoice.CTN}", cardSelectorChoice.CTN * 10);

    public static List<(string Name, int CatalogId)> AllCards() => [("Black Lotus", 1), ("Shock", 2)];

    public static int SecondsUntil(DateTime serverTime) => (int)(serverTime - DateTime.UnixEpoch).TotalSeconds;

    public static bool SubmitDeck(IMatch match, IDeck deck)
    {
        SubmittedDeck = deck;
        return true;
    }

    public static void Wish(ICardWishAction cardWishAction, int catalogId) => WishedCatalogId = catalogId;
}
