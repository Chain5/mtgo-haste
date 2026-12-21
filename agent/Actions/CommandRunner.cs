using System;
using System.Collections.Generic;
using System.Linq;
using Haste.Agent.Reading;
using Haste.Protocol;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Actions;

/// <summary>Executes in MTGO what the player chose in the client, the same way MTGO's own game table does.</summary>
internal static class CommandRunner
{
    /// <summary>Returns null when the command was sent to MTGO, otherwise the reason it was refused.</summary>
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
            if (gameAction is IOrderingAction orderingAction)
                return Order(game, orderingAction, command.Targets ?? []);

            string? refusal = Choose(game, gameAction, command.Choice)
                ?? (cardAction is null ? null : ChooseModesAndTargets(cardAction, command.Modes ?? [], command.Targets ?? []));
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

    // MTGO only allows multi-step passing (until response, through the turn) on a prompt's OK button.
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

        // Same sequence as MTGO: first the damage division, then the OK that closes the prompt. The division creates a new
        // game state, which makes the OK's timestamp stale, so the timestamp check is skipped.
        amounts.ForEach(entry => entry.Distribution.Value = entry.Amount);
        game.ExecuteAction(assignment);
        okAction.IgnoreThisTimestamp();
        game.ExecuteAction(okAction);
        return null;
    }

    private static string? Order(IGame game, IOrderingAction orderingAction, List<TargetChoiceT> targetChoices)
    {
        var cardIds = targetChoices.SelectMany(targetChoice => targetChoice.TargetIds ?? []).ToList();
        var offeredCards = orderingAction.OrderedTargets.ToList();
        if (!cardIds.OrderBy(cardId => cardId).SequenceEqual(offeredCards.Select(gameCard => gameCard.Id).OrderBy(cardId => cardId)))
            return "These are not the cards to put in order";

        // Same sequence as MTGO: send the new order only if the player changed it, then the OK with its stale timestamp
        // ignored. See AssignDamage.
        if (!cardIds.SequenceEqual(offeredCards.Select(gameCard => gameCard.Id)))
        {
            orderingAction.OrderedTargets.Clear();
            cardIds.ForEach(cardId => orderingAction.OrderedTargets.Add(offeredCards.First(gameCard => gameCard.Id == cardId)));
            game.ExecuteAction(orderingAction);
        }
        if (game.Prompt.Options.Values.SelectMany(gameActions => gameActions).FirstOrDefault(GameActions.IsOk) is IGameAction okAction)
        {
            okAction.IgnoreThisTimestamp();
            game.ExecuteAction(okAction);
        }
        return null;
    }

    private static string? Choose(IGame game, IGameAction gameAction, int choice)
    {
        if (gameAction is INumericAction numericAction && GameActions.HasNumberToType(numericAction))
        {
            if (choice < numericAction.Minimum || choice > numericAction.Maximum)
                return "This number is not allowed";
            numericAction.ChosenNumber = choice;
            return null;
        }

        List<(string Name, int CatalogId, System.Action Choose)> choices = GameActions.ChoicesOf(game, gameAction);
        if (choices.Count == 0)
        {
            return gameAction is IManaPoolAction or INumericAction or ISelectFromListAction or ISelectPlayerAction
                    or ICardSelectorAction or ICardWishAction
                ? "There is nothing to choose"
                : null;
        }
        if (choice < 0 || choice >= choices.Count)
            return "This choice does not exist";
        choices[choice].Choose();
        return null;
    }

    private static string? ChooseModesAndTargets(ICardAction cardAction, List<byte> chosenModes, List<TargetChoiceT> targetChoices)
    {
        List<(ITargetSet TargetSet, List<int> TargetIds)> questions;
        if (GameActions.HasModesToChoose(cardAction))
        {
            ResetModes(cardAction);
            List<ChoosableMode> modes = GameActions.ModesOf(cardAction);
            var counts = modes.ToDictionary(mode => mode.Index, mode => chosenModes.Count(chosenMode => chosenMode == mode.Index));
            if (counts.Values.Sum() != chosenModes.Count || modes.Any(mode => counts[mode.Index] > mode.Maximum)
                || chosenModes.Count < cardAction.ModeMinChoices || modes.Sum(mode => counts[mode.Index] * mode.Weight) > cardAction.ModeMaxChoices)
            {
                return "These modes cannot be chosen";
            }

            // MTGO expects the target sets in this order: the shared ones first, then those of each chosen mode, repeated once
            // per time the mode was chosen.
            questions = QuestionsOf(cardAction, 0, 1, targetChoices);
            foreach (ChoosableMode mode in modes.Where(mode => mode.Id != 0 && counts[mode.Index] > 0))
                questions.AddRange(QuestionsOf(cardAction, mode.Id, counts[mode.Index], targetChoices));
            cardAction.ModeChoiceMapping = string.Concat(chosenModes.OrderBy(chosenMode => chosenMode));
            cardAction.Targets.Clear();
            questions.ForEach(question => cardAction.Targets.Add(question.TargetSet));
        }
        else
        {
            questions = cardAction.Targets?.Select((targetSet, index) => (targetSet, TargetIdsFor(targetChoices, index, 0))).ToList() ?? [];
        }

        return GameActions.NeedsTargets(cardAction)
            ? questions.Select(question => ChooseTargets(question.TargetSet, question.TargetIds)).FirstOrDefault(refusal => refusal is not null)
            : null;
    }

    private static List<(ITargetSet TargetSet, List<int> TargetIds)> QuestionsOf(
        ICardAction cardAction, uint modeId, int timesChosen, List<TargetChoiceT> targetChoices)
    {
        var targetSets = cardAction.Targets.Select((targetSet, index) => (TargetSet: targetSet, Index: index))
            .Where(entry => entry.TargetSet.RelatedPropertyKey == modeId).ToList();
        return Enumerable.Range(0, timesChosen)
            .SelectMany(time => targetSets.Select(entry =>
                (time == 0 ? entry.TargetSet : MtgoPlay.CopyOf(entry.TargetSet), TargetIdsFor(targetChoices, entry.Index, time))))
            .ToList();
    }

    private static List<int> TargetIdsFor(List<TargetChoiceT> targetChoices, int targetSetIndex, int time) =>
        targetChoices.Where(targetChoice => targetChoice.TargetSet == targetSetIndex).ElementAtOrDefault(time)?.TargetIds ?? [];

    private static string? ChooseTargets(ITargetSet targetSet, List<int> targetIds)
    {
        RemoveTargets(targetSet);

        List<(ITargetable Target, int Amount)> chosenTargets = [];
        foreach (IGrouping<int, int> sameTarget in targetIds.GroupBy(targetId => targetId))
        {
            // MTGO narrows the legal targets after each pick, for spells such as "two creatures with the same controller".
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
        return null;
    }

    // The same action object stays on the card, so roll back our partial choices before MTGO's own table sees them.
    private static void Undo(ICardAction? cardAction) => AgentLog.Guard(() =>
    {
        if (cardAction is null)
            return;

        foreach (ITargetSet targetSet in cardAction.Targets ?? [])
            RemoveTargets(targetSet);

        if (GameActions.HasModesToChoose(cardAction))
            ResetModes(cardAction);
    });

    private static void ResetModes(ICardAction cardAction)
    {
        cardAction.FinalizeInitialTargetsForModals(); // MTGO skips this when no mode has targets, and then cannot reset the modes.
        cardAction.ResetModalInformation();
    }

    private static void RemoveTargets(ITargetSet targetSet)
    {
        foreach (ITargetable target in targetSet.CurrentTargets?.ToList() ?? [])
            targetSet.RemoveTarget(target);
    }
}
