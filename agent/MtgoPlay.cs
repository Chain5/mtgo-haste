using System;
using System.Collections.Generic;
using System.Linq;
using WotC.MtGO.Client.Common.ServiceLocation;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Core;
using WotC.MtGO.Client.Model.Play;
using WotC.MtGO.Client.Model.Play.Actions;
using WotC.MtGO.Client.Model.Play.ClientActions;

namespace Haste.Agent;

/// <summary>Calls that need MTGO's concrete classes, not just its interfaces. The tests run without MTGO and provide their own version.</summary>
internal static class MtgoPlay
{
    /// <summary>Duplicates a target set, for a mode that is chosen twice.</summary>
    public static ITargetSet CopyOf(ITargetSet targetSet)
    {
        var copy = TargetSet.Create(
            targetSet.AdditionalReminderText, targetSet.Description, targetSet.Comments, targetSet.TotalToAssign, targetSet.MinimumTargets,
            targetSet.MaximumTargets, targetSet.PutOnStackWithoutTargets, targetSet.StartDamageAmountsAtOne, targetSet.DoubleAmountAfter,
            targetSet.ConfirmBeforeTargetingOwnCard, targetSet.TargetRequirements, targetSet.RelatedPropertyKey);
        copy.AddLegalTarget(targetSet.LegalTargets);
        return copy;
    }

    /// <summary>Returns an empty list when every mode has weight one, as on most cards.</summary>
    public static List<int> ModeWeightsOf(ICardAction cardAction)
    {
        List<int> weights = [];
        if (cardAction is CardAction { Properties: PropertyContainer properties })
        {
            while (properties.TryGetIntegerProperty(MagicProperty.ACTION_MODAL_CHOICE_WEIGHT0 + (uint)weights.Count, out int weight))
                weights.Add(weight);
        }
        return weights;
    }

    public static (string Name, int CatalogId) CardOf(CardSelectorChoice cardSelectorChoice)
    {
        ICardDefinition cardDefinition = ObjectProvider.Get<ICardDataManager>().GetCardDefinitionForTextureNumber(cardSelectorChoice.CTN);
        return (cardDefinition.Name, cardDefinition.Id);
    }

    /// <summary>One printing per card name: the list MTGO offers when the player may pick any card.</summary>
    public static List<(string Name, int CatalogId)> AllCards() =>
        ObjectProvider.Get<ICardDataManager>().CollectionItemsAll
            .Where(card => card.IsCard && !card.IsNonMtgoCard && !card.IsPremium && card.BorderColor != CardBorderColor.Gold)
            .GroupBy(card => card.Name)
            .Select(sameName => (Name: sameName.Key, CatalogId: sameName.First().Id))
            .OrderBy(card => card.Name)
            .ToList();

    /// <summary>Measured against the server clock, which is the authoritative one.</summary>
    public static int SecondsUntil(DateTime serverTime) => (int)new ServerClockTimeKeeper(serverTime).TimeRemaining().TotalSeconds;

    public static void RequestDeck(IMatch match) => match.Process(PlayerEventActions.RequestDeckUpdate());

    public static bool SubmitDeck(IMatch match, IDeck deck)
    {
        match.Process(PlayerEventActions.DisconnectPriorGameBeforeSideboarding()); // MTGO does this when it opens its own sideboarding window.
        return match.Process(PlayerEventActions.SubmitSideboardDeck(deck));
    }

    public static void Wish(ICardWishAction cardWishAction, int catalogId) =>
        cardWishAction.WishedCard = ObjectProvider.Get<ICardDataManager>().GetCardDefinitionForCatId(catalogId);
}
