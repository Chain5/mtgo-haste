using System;
using System.Collections.Generic;
using System.Linq;
using Haste.Agent.Reading;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Actions;

/// <summary>
/// Describes what each MTGO action needs from the player. <see cref="GameReader"/> sends the question and
/// <see cref="CommandRunner"/> applies the answer, so both must see the same lists in the same order.
/// </summary>
internal static class GameActions
{
    // Above this many values, the player types the number instead of picking from a list.
    private const int MaxListedNumbers = 24;

    private static List<(string Name, int CatalogId)>? _allCards; // Cached: sorting takes a moment and the list never changes.

    /// <summary>The prompt's options, plus the action that pays with mana from the pool.</summary>
    public static List<IGameAction> OfPrompt(IGame game)
    {
        List<IGameAction> options = game.Prompt?.Options?.Values.SelectMany(gameActions => gameActions)
            .Where(gameAction => gameAction is not null).ToList() ?? [];

        // When a number must be chosen, OK means "confirm this number"; MTGO never sends it on its own.
        if (options.OfType<INumericAction>().Any())
            options.RemoveAll(IsOk);
        // Same for damage assignment: OK alone would accept MTGO's proposed division. See CommandRunner.
        if (options.OfType<ICombatDamageAssignmentAction>().Any())
            options.RemoveAll(IsOk);
        if (options.OfType<IOrderingAction>().Any())
            options.RemoveAll(IsOk);
        // MTGO always keeps this action available, even when the pool is empty.
        if (ManaPoolOf(game)?.ManaAction is IManaPoolAction manaPoolAction && ChoicesOf(game, manaPoolAction).Count > 0)
            options.Add(manaPoolAction);
        return options;
    }

    /// <summary>True for the button that closes the prompt.</summary>
    public static bool IsOk(IGameAction gameAction) => gameAction is { ActionType: ActionType.ChooseOption, IsDefault: true };

    public static bool IsSupported(IGameAction gameAction) => gameAction.ActionType is ActionType.ChooseOption
        or ActionType.CardAction or ActionType.ChooseNumber or ActionType.ChoosePlayer or ActionType.ChoosePile
        or ActionType.PayMana or ActionType.DistributeAmongTargets or ActionType.SelectFromList or ActionType.OKWithManaBurnPrompt
        or ActionType.OrderTargets or ActionType.CardSelector or ActionType.WishCard;

    /// <summary>True when there are too many numbers to list in <see cref="ChoicesOf"/>.</summary>
    public static bool HasNumberToType(INumericAction numericAction) =>
        (long)numericAction.Maximum - numericAction.Minimum >= MaxListedNumbers;

    /// <summary>
    /// The values the player must pick from. Empty for an action that needs no choice. The catalog id is 0 unless the choice
    /// is a card the player can look at.
    /// </summary>
    // ponytail: "name a card" builds about 25,000 choices every time the table is read. Cache them if MTGO stutters there.
    public static List<(string Name, int CatalogId, Action Choose)> ChoicesOf(IGame game, IGameAction gameAction)
    {
        switch (gameAction)
        {
            case IManaPoolAction manaPoolAction when ReferenceEquals(manaPoolAction, ManaPoolOf(game)?.ManaAction):
                return GameCapture.ReadManaPool(ManaPoolOf(game))
                    .Where(manaPoolItem => manaPoolItem.Amount > 0 && manaPoolAction.ManaPoolColors.HasFlag(manaPoolItem.Color))
                    .Select(manaPoolItem => Choice(
                        $"{SymbolOf(manaPoolItem.Color)} Use {manaPoolItem.Color} mana {manaPoolItem.RestrictionString}".TrimEnd(),
                        () => (manaPoolAction.SelectedItem, manaPoolAction.SelectedID) = (manaPoolItem.Color, manaPoolItem.ID)))
                    .ToList();
            case IManaPoolAction chooseColorAction:
                return new[]
                {
                    MagicColors.White, MagicColors.Blue, MagicColors.Black, MagicColors.Red, MagicColors.Green, MagicColors.Colorless,
                }
                    .Where(color => chooseColorAction.ManaPoolColors.HasFlag(color))
                    .Select(color => Choice($"{SymbolOf(color)} {color}", () => chooseColorAction.SelectedItem = color))
                    .ToList();
            case INumericAction numericAction:
                if (HasNumberToType(numericAction))
                    return [];

                return Enumerable.Range(numericAction.Minimum, Math.Max(0, numericAction.Maximum - numericAction.Minimum + 1))
                    .Select(number => Choice(number.ToString(), () => numericAction.ChosenNumber = number))
                    .ToList();
            case ISelectFromListAction selectFromListAction:
                return selectFromListAction.AvailableItems
                    .Select(item => Choice(item.Name, () => selectFromListAction.SelectedValue = item))
                    .ToList();
            case ISelectPlayerAction selectPlayerAction:
                return selectPlayerAction.AvailablePlayers
                    .Select(player => Choice(player.Name, () => selectPlayerAction.SelectedPlayer = player))
                    .ToList();
            case ICardSelectorAction cardSelectorAction:
                return cardSelectorAction.Choices.Where(cardSelectorChoice => cardSelectorChoice.CanChoose)
                    .Select(cardSelectorChoice =>
                    {
                        (string name, int catalogId) = MtgoPlay.CardOf(cardSelectorChoice);
                        return Choice(name, () => cardSelectorAction.SelectedCard = cardSelectorChoice.CTN, catalogId);
                    })
                    .ToList();
            case ICardWishAction cardWishAction:
                _allCards ??= MtgoPlay.AllCards();
                return _allCards.Select(card => Choice(card.Name, () => MtgoPlay.Wish(cardWishAction, card.CatalogId))).ToList();
            default:
                return [];
        }
    }

    public static string? ConfirmTextOf(IGameAction gameAction) => gameAction switch
    {
        { ActionType: ActionType.OKWithManaBurnPrompt } => "The mana left in your pool will be lost.",
        ICardAction { ConfirmModeString: string confirmText } => string.IsNullOrWhiteSpace(confirmText) ? Texts.AreYouSure : confirmText,
        _ => null,
    };

    /// <summary>False when every target set is marked PutOnStackWithoutTargets: MTGO asks for those targets later.</summary>
    public static bool NeedsTargets(ICardAction cardAction) =>
        cardAction.Targets?.Any(targetSet => !targetSet.PutOnStackWithoutTargets) == true;

    /// <summary>Only X spells let the player assign less than the total; for those, MTGO starts every target at one.</summary>
    public static bool MustAssignAll(ITargetSet targetSet) => targetSet.IsDistributedAmongTargets && !targetSet.StartDamageAmountsAtOne;

    /// <summary>Also false for an action that already represents a fixed mode choice; see <see cref="ICardAction.GroupName"/>.</summary>
    public static bool HasModesToChoose(ICardAction cardAction) =>
        !string.IsNullOrEmpty(cardAction.ModeChoiceMapping) && string.IsNullOrEmpty(cardAction.GroupName);

    /// <summary>The modes listed in the action's mapping: a string holding each mode's digit, repeated once per time it can be chosen.</summary>
    public static List<ChoosableMode> ModesOf(ICardAction cardAction)
    {
        List<int> weights = MtgoPlay.ModeWeightsOf(cardAction);
        return (cardAction.ModeChoiceMapping ?? "").GroupBy(digit => digit - '0')
            .Where(sameMode => sameMode.Key >= 0 && sameMode.Key < (cardAction.ModeOptions?.Length ?? 0))
            .OrderBy(sameMode => sameMode.Key)
            .Select(sameMode =>
            {
                int weight = Math.Max(1, weights.ElementAtOrDefault(sameMode.Key));
                return new ChoosableMode(
                    (byte)sameMode.Key, cardAction.ModeIDs?.ElementAtOrDefault(sameMode.Key) ?? 0, cardAction.ModeOptions![sameMode.Key],
                    sameMode.Count() / weight, weight);
            })
            .ToList();
    }

    // Same notation as card text, e.g. "{G}"; the client renders it as a symbol.
    private static string SymbolOf(MagicColors color) => $"{{{(color == MagicColors.Blue ? 'U' : color.ToString()[0])}}}";

    private static IManaPool? ManaPoolOf(IGame game) => GameCapture.FindLocalPlayer(game)?.ManaPool;

    private static (string Name, int CatalogId, Action Choose) Choice(string name, Action choose, int catalogId = 0) =>
        (name, catalogId, choose);
}

/// <summary>One mode of a modal ("choose one") card. The total weight of the chosen modes must not exceed the card's maximum.</summary>
internal readonly struct ChoosableMode(byte index, uint id, string text, int maximum, int weight)
{
    public byte Index { get; } = index;
    public uint Id { get; } = id;
    public string Text { get; } = text;
    public int Maximum { get; } = maximum;
    public int Weight { get; } = weight;
}
