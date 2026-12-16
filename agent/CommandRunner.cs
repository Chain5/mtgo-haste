using System;
using System.Collections.Generic;
using System.Linq;
using Haste.Protocol;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>Does in MTGO what the player chose in the client, the same way MTGO's own table does it.</summary>
internal static class CommandRunner
{
    /// <summary>Null when the command went to MTGO, otherwise why it did not.</summary>
    public static string? Run(IGame game, CommandT command)
    {
        if (game.IsReplay)
            return "This is a replay";

        IReadOnlyList<IGameAction>? gameActions = command.CardId == 0
            ? GameActions.OfPrompt(game)
            : GameCapture.ReadCards(game).FirstOrDefault(gameCard => gameCard.Id == command.CardId)?.Actions?.ToList<IGameAction>();
        if (gameActions is null || command.ActionId >= gameActions.Count)
            return "This is not possible any more";

        IGameAction gameAction = gameActions[(int)command.ActionId];
        if (!GameActions.IsSupported(gameAction))
            return "Do this one in MTGO";

        var cardAction = gameAction as ICardAction;
        try
        {
            if (gameAction is ICombatDamageAssignmentAction combatDamageAssignmentAction)
                return AssignDamage(game, combatDamageAssignmentAction, command.Targets ?? []);

            string? refusal = Choose(game, gameAction, command.Choice)
                ?? (cardAction is null ? null : ChooseModes(cardAction, command.Modes ?? []) ?? ChooseTargets(cardAction, command.Targets ?? []));
            if (refusal is null)
            {
                gameAction.SelectedModifiers = ModifiersOf(gameAction, command);
                game.ExecuteAction(gameAction);
                return null;
            }
            Undo(cardAction);
            return refusal;
        }
        catch (Exception exception)
        {
            AgentLog.Write(exception.ToString());
            Undo(cardAction);
            return "MTGO refused it";
        }
    }

    // MTGO lets only the OK of a prompt pass more than once.
    private static ActionModifiers ModifiersOf(IGameAction gameAction, CommandT command) =>
        (command.HoldsPriority ? ActionModifiers.RetainPriority : ActionModifiers.None)
        | (GameActions.IsOk(gameAction) ? command.Pass : PassMode.Once) switch
        {
            PassMode.UntilResponse => ActionModifiers.YieldUntilEvent,
            PassMode.ThisTurn => ActionModifiers.YieldThroughThisTurn,
            _ => ActionModifiers.None,
        };

    private static string? AssignDamage(IGame game, ICombatDamageAssignmentAction assignment, List<TargetChoiceT> targetChoices)
    {
        var targetIds = targetChoices.SelectMany(targetChoice => targetChoice.TargetIds ?? []).ToList();
        var amounts = assignment.Distributions
            .Select(distribution => (Distribution: distribution, Amount: targetIds.Count(targetId => targetId == distribution.Target.Id)))
            .ToList();
        if (amounts.Any(entry => entry.Amount < entry.Distribution.Minimum || entry.Amount > entry.Distribution.Maximum)
            || amounts.Sum(entry => entry.Amount) != targetIds.Count
            || targetIds.Count < assignment.MinimumTotal || targetIds.Count > assignment.MaximumTotal)
        {
            return "The damage cannot be divided this way";
        }
        if (game.Prompt.Options.Values.SelectMany(gameActions => gameActions).FirstOrDefault(GameActions.IsOk) is not IGameAction okAction)
            return "This is not possible any more";

        // As MTGO does: first the division, then the OK that closes the prompt. The first one makes a new state of the game,
        // and the OK would be too old for it.
        amounts.ForEach(entry => entry.Distribution.Value = entry.Amount);
        game.ExecuteAction(assignment);
        okAction.IgnoreThisTimestamp();
        game.ExecuteAction(okAction);
        return null;
    }

    private static string? Choose(IGame game, IGameAction gameAction, int choiceIndex)
    {
        List<(string Name, System.Action Choose)> choices = GameActions.ChoicesOf(game, gameAction);
        if (choices.Count == 0)
        {
            return gameAction is IManaPoolAction or INumericAction or ISelectFromListAction or ISelectPlayerAction
                ? "There is nothing to choose"
                : null;
        }
        if (choiceIndex < 0 || choiceIndex >= choices.Count)
            return "This choice does not exist";
        choices[choiceIndex].Choose();
        return null;
    }

    private static string? ChooseModes(ICardAction cardAction, List<byte> chosenModes)
    {
        if (!GameActions.HasModesToChoose(cardAction))
            return null;

        cardAction.ResetModalInformation();
        var modes = GameActions.ModesOf(cardAction).Where(mode => chosenModes.Contains(mode.Index)).ToList();
        if (modes.Count != chosenModes.Count || modes.Count < cardAction.ModeMinChoices || modes.Count > cardAction.ModeMaxChoices)
            return "These modes cannot be chosen";
        cardAction.ModeChoiceMapping = string.Concat(modes.Select(mode => mode.Index));
        return null;
    }

    private static string? ChooseTargets(ICardAction cardAction, List<TargetChoiceT> targetChoices)
    {
        if (!GameActions.NeedsTargets(cardAction))
            return null;

        var allTargetSets = cardAction.Targets.ToList();
        List<ITargetSet> neededTargetSets = allTargetSets;
        if (GameActions.HasModesToChoose(cardAction))
        {
            // MTGO reads the sets in this order: the common ones, then those of each chosen mode.
            neededTargetSets = allTargetSets.Where(targetSet => targetSet.RelatedPropertyKey == 0)
                .Concat(GameActions.ModesOf(cardAction).Where(mode => mode.Id != 0)
                    .SelectMany(mode => allTargetSets.Where(targetSet => targetSet.RelatedPropertyKey == mode.Id)))
                .ToList();
            cardAction.Targets.Clear();
            neededTargetSets.ForEach(cardAction.Targets.Add);
        }

        foreach (ITargetSet targetSet in neededTargetSets)
        {
            int index = allTargetSets.IndexOf(targetSet);
            var targetIds = targetChoices.Where(targetChoice => targetChoice.TargetSet == index)
                .SelectMany(targetChoice => targetChoice.TargetIds ?? []).ToList();
            RemoveTargets(targetSet);

            List<(ITargetable Target, int Amount)> chosenTargets = [];
            foreach (IGrouping<int, int> sameTarget in targetIds.GroupBy(targetId => targetId))
            {
                // MTGO narrows the legal targets after each one, for spells such as "two creatures with the same controller".
                ITargetable? target = targetSet.LegalTargets.FirstOrDefault(legalTarget => legalTarget.Id == sameTarget.Key);

                if (target is null || targetSet.CurrentTargets.Count >= targetSet.MaximumTargets)
                    return "These targets are not legal together";

                targetSet.AddTarget(target);
                chosenTargets.Add((target, sameTarget.Count()));
            }

            if (targetSet.CurrentTargets.Count < targetSet.MinimumTargets && !targetSet.PutOnStackWithoutTargets)
                return "Some targets are missing";

            if (targetSet.IsDistributedAmongTargets)
            {
                if (targetIds.Count > targetSet.TotalToAssign)
                    return "That is more than you can divide";
                if (targetIds.Count < targetSet.TotalToAssign && GameActions.MustAssignAll(targetSet))
                    return "Something is left to divide";
                chosenTargets.ForEach(chosenTarget => targetSet.ModifyTargetValue(chosenTarget.Target, chosenTarget.Amount));
            }
        }
        return null;
    }

    // The same action object stays on the card: MTGO's own table must not find our half-made choice on it.
    private static void Undo(ICardAction? cardAction) => AgentLog.Guard(() =>
    {
        if (cardAction is null)
            return;

        foreach (ITargetSet targetSet in cardAction.Targets ?? [])
            RemoveTargets(targetSet);

        if (GameActions.HasModesToChoose(cardAction))
            cardAction.ResetModalInformation();
    });

    private static void RemoveTargets(ITargetSet targetSet)
    {
        foreach (ITargetable target in targetSet.CurrentTargets?.ToList() ?? [])
            targetSet.RemoveTarget(target);
    }
}
