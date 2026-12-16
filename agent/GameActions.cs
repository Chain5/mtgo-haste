using System;
using System.Collections.Generic;
using System.Linq;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>
/// What the actions of MTGO need from the player. <see cref="GameReader"/> asks it, <see cref="CommandRunner"/> applies the
/// answer: both must see the same lists in the same order.
/// </summary>
internal static class GameActions
{
    // ponytail: a longer list (every creature type) is left to MTGO, until the client has a list that scrolls.
    public const int MaxChoices = 24;

    /// <summary>The options of the prompt, and the action that pays with the mana in the pool.</summary>
    public static List<IGameAction> OfPrompt(IGame game)
    {
        List<IGameAction> options = game.Prompt?.Options?.Values.SelectMany(gameActions => gameActions)
            .Where(gameAction => gameAction is not null).ToList() ?? [];

        // With a number to choose, OK means "this number": MTGO never sends it alone.
        if (options.OfType<INumericAction>().Any())
            options.RemoveAll(IsOk);
        // The same for a division of damage: alone, OK would leave it as MTGO proposes. See CommandRunner.
        if (options.OfType<ICombatDamageAssignmentAction>().Any())
            options.RemoveAll(IsOk);
        // MTGO keeps this action there all the time, also with an empty pool.
        if (ManaPoolOf(game)?.ManaAction is IManaPoolAction manaPoolAction && ChoicesOf(game, manaPoolAction).Count > 0)
            options.Add(manaPoolAction);
        return options;
    }

    /// <summary>The button that closes the prompt.</summary>
    public static bool IsOk(IGameAction gameAction) => gameAction is { ActionType: ActionType.ChooseOption, IsDefault: true };

    public static bool IsSupported(IGameAction gameAction) => gameAction.ActionType is ActionType.ChooseOption
        or ActionType.CardAction or ActionType.ChooseNumber or ActionType.ChoosePlayer or ActionType.ChoosePile
        or ActionType.PayMana or ActionType.DistributeAmongTargets or ActionType.SelectFromList or ActionType.OKWithManaBurnPrompt;

    /// <summary>The values the player must pick one of. Empty for an action that needs none.</summary>
    public static List<(string Name, Action Choose)> ChoicesOf(IGame game, IGameAction gameAction)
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
                // ponytail: only the first MaxChoices numbers, the rest in MTGO.
                long numberCount = Math.Min((long)numericAction.Maximum - numericAction.Minimum + 1, MaxChoices);
                return Enumerable.Range(numericAction.Minimum, (int)Math.Max(0, numberCount))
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
            default:
                return [];
        }
    }

    public static string? ConfirmTextOf(IGameAction gameAction) => gameAction switch
    {
        { ActionType: ActionType.OKWithManaBurnPrompt } => "The mana left in your pool will be lost.",
        ICardAction { ConfirmModeString: string confirmText } => string.IsNullOrWhiteSpace(confirmText) ? "Are you sure?" : confirmText,
        _ => null,
    };

    /// <summary>MTGO asks later for the targets of an action whose sets are all marked so.</summary>
    public static bool NeedsTargets(ICardAction cardAction) =>
        cardAction.Targets?.Any(targetSet => !targetSet.PutOnStackWithoutTargets) == true;

    /// <summary>Only a spell with X leaves the total to the player: there MTGO starts every target at one.</summary>
    public static bool MustAssignAll(ITargetSet targetSet) => targetSet.IsDistributedAmongTargets && !targetSet.StartDamageAmountsAtOne;

    /// <summary>False also for an action that already stands for its modes: see <see cref="ICardAction.GroupName"/>.</summary>
    public static bool HasModesToChoose(ICardAction cardAction) =>
        !string.IsNullOrEmpty(cardAction.ModeChoiceMapping) && string.IsNullOrEmpty(cardAction.GroupName);

    /// <summary>The modes named by the action's mapping, a string with the digit of each one.</summary>
    // ponytail: each mode once. Cards that let the player choose the same one twice need MTGO for that.
    public static List<(byte Index, uint Id, string Text)> ModesOf(ICardAction cardAction) =>
        (cardAction.ModeChoiceMapping ?? "").Distinct()
            .Select(digit => digit - '0')
            .Where(index => index >= 0 && index < (cardAction.ModeOptions?.Length ?? 0))
            .OrderBy(index => index)
            .Select(index => ((byte)index, cardAction.ModeIDs?.ElementAtOrDefault(index) ?? 0, cardAction.ModeOptions![index]))
            .ToList();

    // As in the text of a card, "{G}": the client draws it.
    private static string SymbolOf(MagicColors color) => $"{{{(color == MagicColors.Blue ? 'U' : color.ToString()[0])}}}";

    private static IManaPool? ManaPoolOf(IGame game) => GameCapture.FindLocalPlayer(game)?.ManaPool;

    private static (string Name, Action Choose) Choice(string name, Action choose) => (name, choose);
}
