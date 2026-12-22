using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Haste.Agent;
using Haste.Agent.Actions;
using Haste.Agent.Pipe;
using Haste.Agent.Reading;
using Haste.Agent.Sessions;
using Haste.Protocol;
using WotC.MTGO.Common;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Chat;
using WotC.MtGO.Client.Model.Chat.ClientActions;
using WotC.MtGO.Client.Model.Collection;
using WotC.MtGO.Client.Model.Play;
using WotC.MtGO.Client.Model.Play.Enums;
using MtgoCounter = WotC.MtGO.Client.Model.Play.Counter;

// Tests GameCapture and GameReader against a fake game built from proxies over MTGO's own interfaces.

IGamePlayer localPlayer = Fake<IGamePlayer>(("SeatNumber", 1), ("Life", 20), ("User", Fake<IUser>(("IsMe", true))));
IGamePlayer opponent = Fake<IGamePlayer>(("SeatNumber", 2), ("Life", 20), ("User", Fake<IUser>()));

// Like MTGO's real mana pool, enumerating this one throws.
IManaPool manaPool = Fake<IManaPool>();
FakeObject.Of(manaPool).GetItem = color => color == MagicColors.Blue
    ? [Fake<IManaPoolItem>(("Amount", 2), ("Color", MagicColors.Blue))]
    : [];
FakeObject.Of(localPlayer)["ManaPool"] = manaPool;

IGameCard island = FakeCard(1, "Island", localPlayer, CardZone.Hand);
IGameCard opponentSecret = FakeCard(2, "Secret in hand", opponent, CardZone.Hand);
IGameCard librarySecret = FakeCard(3, "Secret in library", opponent, CardZone.Library);
IGameCard revealedIsland = FakeCard(-1, "Revealed Island", localPlayer, CardZone.Revealed);
IGameCard revealedSwamp = FakeCard(-1, "Revealed Swamp", localPlayer, CardZone.Revealed);
IGameCard morph = FakeCard(4, "Secret morph", opponent, CardZone.Battlefield);
FakeObject.Of(morph)["IsFaceDown"] = true;

List<IGameCard> cards = [island, opponentSecret, librarySecret, revealedIsland, revealedSwamp, morph];
IGame game = Fake<IGame>(("Players", new List<IGamePlayer> { localPlayer, opponent }), ("LocalPlayerIndex", 0));
FakeObject.Of(game).GetCardZone = (zone, player) => FakeZone(cards.Where(card => card.Zone.CardZone == zone && (player is null || card.Owner == player)));

GameCapture gameCapture = new(game);

List<string> firstReading = gameCapture.ReadChanges();
Check(firstReading.Count == 9, "the first reading has the game, 2 players and 6 cards, two of them with the same id -1");
Check(firstReading.Any(line => line.Contains("Island")), "the player's own hand is named");
Check(!firstReading.Any(line => line.Contains("Secret")), "a card the player cannot see is never named");
Check(gameCapture.ReadChanges().Count == 0, "nothing changed, nothing written");

Check(firstReading.Any(line => line.Contains("2 Blue")), "the mana pool is read");

FakeObject.Of(opponent)["Life"] = 17;
cards.Remove(island);
List<string> changes = gameCapture.ReadChanges();
Check(changes.Count == 2, "only what changed is written");
Check(changes.Any(line => line.Contains("\"life\":17")), "the new life total is written");
Check(changes.Any(line => line.Contains("\"removed\":\"card 1\"")), "a card that is gone is written as removed");

FakeObject.Of(morph)["IsTapped"] = new NotSupportedException("MTGO says no");
changes = gameCapture.ReadChanges();
Check(changes.Count == 1 && changes[0].Contains("MTGO says no"), "a property that fails costs only itself");

Check(JsonText.Of(new Dictionary<string, object?> { ["a\"b\n"] = new List<object?> { 1, 2.5, null, true, "è\\" }, ["c"] = new Dictionary<string, int> { ["d"] = -1 } })
    == """{"a\"b\u000a":[1,2.5,null,true,"è\\"],"c":{"d":-1}}""", "the recording is valid JSON");

IGame otherGame = Fake<IGame>(("Players", new List<IGamePlayer> { opponent }), ("LocalPlayerIndex", 0));
Check(GameCapture.FindLocalPlayer(otherGame) is null, "in somebody else's game nobody is the local player");

// The same game, read through the protocol.
FakeObject.Of(morph)["IsTapped"] = false;
FakeObject.Of(game)["CurrentPhase"] = GamePhase.Upkeep;
GameReader gameReader = new(game);

UpdateT snapshot = gameReader.ReadUpdate()!;
Check(snapshot.IsSnapshot && snapshot.Sequence == 1, "the first update is a snapshot");
Check(snapshot.Game.Phase == Phase.Upkeep, "the phase is translated");
Check(snapshot.Players.Single(player => player.IsLocal).Mana.Single().Amount == 2, "the mana pool is sent");
Check(snapshot.Cards.Count == 5 && snapshot.Cards.Select(card => card.Id).Distinct().Count() == 5, "revealed cards get their own id");
Check(snapshot.Cards.All(card => card.Name?.Contains("Secret") != true), "a card the player cannot see is sent without its name");
Check(snapshot.Cards.Count(card => card.IsHidden) == 3, "and it is marked as hidden");
Check(snapshot.Cards.All(card => card.Subtypes.Count == (card.IsHidden ? 0 : 1)), "nor with its types");
Check(gameReader.ReadUpdate() is null, "nothing changed, nothing sent");

FakeObject.Of(morph)["IsTapped"] = true;
cards.Remove(opponentSecret);
UpdateT update = gameReader.ReadUpdate()!;
Check(!update.IsSnapshot && update.Sequence == 2, "the next update follows");
Check(update.Game is null && update.Players.Count == 0, "what did not change is not sent");
Check(update.Cards.Single().IsTapped && update.RemovedCardIds.Single() == 2, "only the changed card and the removed one are sent");
Check(gameReader.LastSnapshot() is { Sequence: 2, Cards.Count: 4 }, "a new client gets the whole game, up to the last update");

Check(gameReader.TableSequence == 2, "a card that changed makes older answers stale");
FakeObject.Of(opponent)["Life"] = 16;
Check(gameReader.ReadUpdate()!.Sequence == 3 && gameReader.TableSequence == 2, "a life total or a clock does not");
int otherCardId = snapshot.Cards.First(card => card.Id is not 4 and not 2).Id;
Check(gameReader.IsStale(new() { Sequence = 1 }), "an answer to the prompt is stale after any card changed");
Check(gameReader.IsStale(new() { CardId = 4, Sequence = 1 }), "so is an action of the card that changed");
Check(!gameReader.IsStale(new() { CardId = otherCardId, Sequence = 1 }), "but not an action of another card: the next land, the next attacker");
Check(gameReader.IsStale(new() { CardId = 2, Sequence = 3 }), "nor can a card that is gone act");
FakeObject.Of(game)["CurrentPhase"] = GamePhase.Draw;
gameReader.ReadUpdate();
Check(gameReader.IsStale(new() { CardId = otherCardId, Sequence = 3 }), "a new step makes every action stale");

// A token's rules text exists only in the game, not in its card definition.
IGameCard clue = FakeCard(50, "Clue Token", localPlayer, CardZone.Battlefield);
FakeObject.Of(clue)["Definition"] = Fake<ICardDefinition>(("Id", 136058));
cards.Add(clue);
CardT ReadClue() => new GameReader(game).ReadUpdate()!.Cards.Single(card => card.Id == 50);
Check(ReadClue().PictureId == 0, "a card with no text at all has the usual picture");
FakeObject.Of(clue)["RulesText"] = "{2}, Sacrifice this token: Draw a card.";
int cluePictureId = ReadClue().PictureId;
Check(cluePictureId < 0 && ReadClue().PictureId == cluePictureId, "a text that is not printed has its own picture, always the same");
FakeObject.Of(clue)["RulesText"] = "Flying";
Check(ReadClue().PictureId is < 0 and var otherPictureId && otherPictureId != cluePictureId, "and another text has another one");
FakeObject.Of(clue)["Definition"] = Fake<ICardDefinition>(("Id", 136058), ("RulesText", "Flying"));
Check(ReadClue().PictureId == 0, "a printed text is already in the usual picture");
cards.Remove(clue);

// Commands. MTGO's ExecuteAction is replaced by a stub that records what it was asked to send.
List<string> sent = [];
FakeObject.Of(game).Methods["ExecuteAction"] = arguments =>
{
    sent.Add(arguments[0] is ICardAction cardAction ? DescribeCardAction(cardAction) : ((IGameAction)arguments[0]!).Name);
    return null;
};

IGameCard bear = FakeCard(7, "Bear", opponent, CardZone.Battlefield);
IGameCard wolf = FakeCard(9, "Wolf", opponent, CardZone.Battlefield);
IGameCard spell = FakeCard(20, "Spell", localPlayer, CardZone.Hand);
cards.AddRange([bear, wolf, spell]);

GiveAction(spell, FakeCardAction("Cast", FakeTargetSet(1, 1, [bear])));
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7)] }) is null && sent.Last() == "Cast [7]", "a spell is cast on its target");
Check(Run(new() { CardId = 20, Targets = [Targets(0, 9)] }) is not null, "a target that is not legal is refused");
Check(Run(new() { CardId = 20 }) is not null, "a missing target is refused");
Check(Run(new() { CardId = 20, ActionId = 1 }) is not null, "an action that is gone is refused");
Check(Run(new() { CardId = 99 }) is not null, "a card that is gone is refused");
Check(sent.Count == 1, "what is refused is never sent");

ITargetSet twoTargets = FakeTargetSet(2, 2, [bear, wolf]);
GiveAction(spell, FakeCardAction("Cast", twoTargets));
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7, 1234)] }) is not null, "one illegal target refuses all");
Check(!twoTargets.CurrentTargets.Any(), "and leaves nothing chosen behind");

ITargetSet fiveDamage = FakeTargetSet(1, 5, [bear, wolf], ("IsDistributedAmongTargets", true), ("TotalToAssign", 3));
GiveAction(spell, FakeCardAction("Cast", fiveDamage));
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7, 9, 7)] }) is null && sent.Last() == "Cast [7x2,9x1]", "damage is divided");
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7, 9)] }) is not null, "all of it must be assigned");
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7, 9, 7, 7)] }) is not null, "and no more than that");
FakeObject.Of(fiveDamage)["StartDamageAmountsAtOne"] = true;
Check(Run(new() { CardId = 20, Targets = [Targets(0, 7, 9)] }) is null, "with X the player decides the total");

// Cast into the Fire: damage to creatures (mode 0) or exile an artifact (mode 1).
ICardAction modalAction = FakeCardAction(
    "Cast", FakeTargetSet(0, 2, [bear, wolf], ("RelatedPropertyKey", 100u)), FakeTargetSet(1, 1, [morph], ("RelatedPropertyKey", 101u)));
foreach ((string name, object value) in new (string, object)[]
{
    ("ModeOptions", new[] { "Damage", "Exile" }), ("ModeIDs", new[] { 100u, 101u }), ("ModeChoiceMapping", "01"),
    ("ModeMinChoices", 1u), ("ModeMaxChoices", 1u),
})
{
    FakeObject.Of(modalAction)[name] = value;
}
var allTargetSets = modalAction.Targets.ToList();
FakeObject.Of(modalAction).Methods["ResetModalInformation"] = _ =>
{
    FakeObject.Of(modalAction)["ModeChoiceMapping"] = "01";
    modalAction.Targets.Clear();
    allTargetSets.ForEach(modalAction.Targets.Add);
    return null;
};
GiveAction(spell, modalAction);
ActionT sentAction = gameReader.ReadUpdate()!.Cards.Single(card => card.Id == 20).Actions.Single();
Check(sentAction.Modes.Count == 2 && sentAction.TargetSets.Select(targetSet => (int)targetSet.Mode).SequenceEqual([0, 1]), "every target set names its mode");
Check(Run(new() { CardId = 20, Modes = [1], Targets = [Targets(1, 4)] }) is null && sent.Last() == "Cast mode 1 [4]", "only the chosen mode is sent");
Check(Run(new() { CardId = 20, Modes = [0, 1], Targets = [Targets(1, 4)] }) is not null, "no more modes than allowed");
Check(modalAction.Targets.Count == 2, "a refusal leaves the modes as they were");

// Mystic Confluence: choose three modes, possibly the same one more than once; each choice asks for its own targets.
ITargetSet firstBounce = FakeTargetSet(1, 1, [bear, wolf], ("RelatedPropertyKey", 100u));
MtgoPlay.Copies[firstBounce] = FakeTargetSet(1, 1, [bear, wolf], ("RelatedPropertyKey", 100u));
ICardAction confluence = FakeCardAction("Cast", firstBounce);
foreach ((string name, object value) in new (string, object)[]
{
    ("ModeOptions", new[] { "Bounce", "Draw" }), ("ModeIDs", new[] { 100u, 101u }), ("ModeChoiceMapping", "000111"),
    ("ModeMinChoices", 3u), ("ModeMaxChoices", 3u),
})
{
    FakeObject.Of(confluence)[name] = value;
}
FakeObject.Of(confluence).Methods["ResetModalInformation"] = _ =>
{
    FakeObject.Of(confluence)["ModeChoiceMapping"] = "000111";
    confluence.Targets.Clear();
    confluence.Targets.Add(firstBounce);
    return null;
};
GiveAction(spell, confluence);
Check(gameReader.ReadUpdate()!.Cards.Single(card => card.Id == 20).Actions.Single().Modes.All(mode => mode is { Maximum: 3, Weight: 1 }), "a mode says how many times");
Check(Run(new() { CardId = 20, Modes = [0, 1, 0], Targets = [Targets(0, 7), Targets(0, 9)] }) is null && sent.Last() == "Cast mode 001 [7] [9]", "the same mode twice has two targets");
Check(Run(new() { CardId = 20, Modes = [0, 0, 1], Targets = [Targets(0, 7)] }) is not null, "and both are needed");
Check(Run(new() { CardId = 20, Modes = [1, 1, 1, 1] }) is not null, "no mode more times than allowed");
MtgoPlay.ModeWeights = [1, 3];
Check(gameReader.ReadUpdate()!.Cards.Single(card => card.Id == 20).Actions.Single().Modes[1] is { Maximum: 1, Weight: 3 }, "a mode can weigh more");
Check(Run(new() { CardId = 20, Modes = [0, 0, 1], Targets = [Targets(0, 7), Targets(0, 9)] }) is not null, "and then the others do not fit");
MtgoPlay.ModeWeights = [];
GiveAction(spell, modalAction);

// The prompt: an OK button, then the mana in the pool.
IGameAction okAction = Fake<IGameAction>(("Name", "OK"), ("ActionType", ActionType.ChooseOption), ("IsDefault", true));
IGamePrompt prompt = Fake<IGamePrompt>(
    ("Text", "Pay {U}"), ("Options", new Dictionary<ActionType, IList<IGameAction>> { [ActionType.ChooseOption] = [okAction] }));
FakeObject.Of(game)["Prompt"] = prompt;
IManaPoolAction manaPoolAction = Fake<IManaPoolAction>(
    ("Name", "Pay"), ("ActionType", ActionType.PayMana), ("ManaPoolColors", MagicColors.Blue | MagicColors.Red));
FakeObject.Of(manaPool)["ManaAction"] = manaPoolAction;

PromptT sentPrompt = gameReader.ReadUpdate()!.Game.Prompt;
Check(sentPrompt.Options.Count == 2 && sentPrompt.Options[1].Choices.SequenceEqual(["{U} Use Blue mana"]), "only mana that is there can be used");
Check(Run(new() { ActionId = 0 }) is null && sent.Last() == "OK", "an option of the prompt is sent");
Check(Run(new() { ActionId = 1, Choice = 0 }) is null && manaPoolAction.SelectedItem == MagicColors.Blue, "the mana is chosen");
Check(Run(new() { ActionId = 1, Choice = 1 }) is not null, "a choice that does not exist is refused");

FakeObject.Of(manaPool).GetItem = _ => [];
Check(gameReader.ReadUpdate()!.Game.Prompt.Options.Count == 1, "with an empty pool there is nothing to pay with");

// Combat damage: an attacker deals 3, at least 1 of it to the bear.
IDistribution bearShare = Fake<IDistribution>(("Target", bear), ("Minimum", 1), ("Maximum", 3), ("Value", 3));
IDistribution wolfShare = Fake<IDistribution>(("Target", wolf), ("Minimum", 0), ("Maximum", 3), ("Value", 0));
FakeObject.Of(game)["Prompt"] = Fake<IGamePrompt>(("Text", "Assign"), ("Options", new Dictionary<ActionType, IList<IGameAction>>
{
    [ActionType.ChooseOption] = [okAction],
    [ActionType.DistributeAmongTargets] = [Fake<ICombatDamageAssignmentAction>(
        ("Name", "Damage"), ("ActionType", ActionType.DistributeAmongTargets), ("MinimumTotal", 3), ("MaximumTotal", 3),
        ("Distributions", new List<IDistribution> { bearShare, wolfShare }))],
}));
ActionT damageOption = gameReader.ReadUpdate()!.Game.Prompt.Options.Single();
Check(damageOption is { Name: "OK", IsDefault: true, MustUseMtgo: false }, "the division takes the place of OK");
Check(damageOption.Damage.Select(share => (share.TargetId, share.Amount)).SequenceEqual([(7, 3), (9, 0)]), "with what MTGO proposes");
Check(Run(new() { Targets = [Targets(0, 7, 9)] }) is not null, "all the combat damage must be assigned");
Check(Run(new() { Targets = [Targets(0, 9, 9, 9)] }) is not null, "nobody gets less than the minimum");
Check(Run(new() { Targets = [Targets(0, 7, 9, 1234)] }) is not null && bearShare.Value == 3, "or damage from nowhere, and nothing changes");
Check(Run(new() { Targets = [Targets(0, 7, 9, 9)] }) is null && (bearShare.Value, wolfShare.Value) == (1, 2), "the damage is divided");
Check(sent.Skip(sent.Count - 2).SequenceEqual(["Damage", "OK"]), "and then confirmed");

// Every other question a prompt can ask.
IOrderingAction orderingAction = Fake<IOrderingAction>(
    ("Name", "Order"), ("ActionType", ActionType.OrderTargets), ("OrderedTargets", new List<IGameCard> { bear, wolf }));
ActionT orderOption = ReadPrompt(orderingAction);
Check(orderOption is { Name: "OK", IsDefault: true, MustUseMtgo: false } && orderOption.OrderedIds.SequenceEqual([7, 9]), "the order takes the place of OK");
int sentBefore = sent.Count;
Check(Run(new() { Targets = [Targets(0, 7)] }) is not null && sent.Count == sentBefore, "a card cannot be left out of the order");
Check(Run(new() { Targets = [Targets(0, 7, 9)] }) is null && sent.Skip(sentBefore).SequenceEqual(["OK"]), "the order as it was needs only OK");
Check(Run(new() { Targets = [Targets(0, 9, 7)] }) is null && orderingAction.OrderedTargets.SequenceEqual([wolf, bear]), "the cards are put in order");
Check(sent.Skip(sentBefore + 1).SequenceEqual(["Order", "OK"]), "and then confirmed");

INumericAction numericAction = Fake<INumericAction>(("Name", "X"), ("ActionType", ActionType.ChooseNumber), ("Minimum", 1), ("Maximum", 3));
Check(ReadPrompt(numericAction) is { Number: null } fewNumbers && fewNumbers.Choices.SequenceEqual(["1", "2", "3"]), "few numbers are a list");
Check(Run(new() { Choice = 2 }) is null && numericAction.ChosenNumber == 3, "and one is picked");
(FakeObject.Of(numericAction)["Maximum"], FakeObject.Of(numericAction)["Initial"]) = (int.MaxValue, 5);
Check(ReadPrompt(numericAction) is { Choices.Count: 0, Number: { Minimum: 1, Maximum: int.MaxValue, Initial: 5 } }, "many are a range");
Check(Run(new() { Choice = 100 }) is null && numericAction.ChosenNumber == 100, "the number is sent as it is");
Check(Run(new() { Choice = 0 }) is not null, "if it is in the range");

ICardSelectorAction cardSelectorAction = Fake<ICardSelectorAction>(("Name", "Dungeon"), ("ActionType", ActionType.CardSelector), ("Choices", new CardSelectorChoice[]
{
    new() { CTN = 5 }, new() { CTN = 6, CanChoose = true },
}));
ActionT selectorOption = ReadPrompt(cardSelectorAction);
Check(selectorOption.Choices.SequenceEqual(["Dungeon 6"]) && selectorOption.ChoiceCatalogIds.SequenceEqual([60]), "only the cards that can be chosen");
Check(Run(new() { ActionId = 1, Choice = 0 }) is null && cardSelectorAction.SelectedCard == 6, "a card is selected");

ICardWishAction cardWishAction = Fake<ICardWishAction>(("Name", "Wish"), ("ActionType", ActionType.WishCard));
Check(ReadPrompt(cardWishAction) is { Choices: ["Black Lotus", "Shock"], ChoiceCatalogIds.Count: 0 }, "any card can be wished for");
Check(Run(new() { Choice = 1 }) is null && MtgoPlay.WishedCatalogId == 2, "and it is the right one");

FakeObject.Of(morph)["IsFaceDown"] = false;
(FakeObject.Of(morph)["RulesText"], FakeObject.Of(morph)["CurrentDungeonRoom"]) = ("Enter:\nCave Entrance @- Scry 1.\nGoblin Lair @- Create a Goblin.", 1);
FakeObject.Of(game)["DungeonCompletions"] = new Dictionary<int, Dictionary<int, int>> { [5] = new() { [0] = 1, [1] = 0 }, [6] = new() { [0] = 2 } };
FakeObject.Of(game).Methods["GetPlayerByServerIndex"] = arguments => (int)arguments[0]! == 0 ? localPlayer : opponent;
UpdateT withDungeon = gameReader.ReadUpdate()!;
Check(withDungeon.Cards.Single().DungeonRoom == "Goblin Lair", "the room of the dungeon is named");
Check(withDungeon.Players.Single() is { IsLocal: true, DungeonsCompleted: 3 }, "the dungeons completed are counted");

FakeObject.Of(bear)["Counters"] = new Dictionary<MtgoCounter, int>
{
    [MtgoCounter.PlusOnePlusOne] = 2, [MtgoCounter.MinusZeroMinusTwo] = 1, [MtgoCounter.Charge] = 1,
};
Check(gameReader.ReadUpdate()!.Cards.Single().Counters.Select(counter => counter.Name).SequenceEqual(["+1/+1", "-0/-2", "charge"]), "counters have their printed name");

// Mana costs of actions.
Check(CostOf("Cast", CardZone.Hand) == "1R", "a spell costs what is on the card");
Check(CostOf("Cast", CardZone.Graveyard, "Flashback {2R}") == "2R", "from the graveyard, its flashback");
Check(CostOf("Cast", CardZone.Hand, "You may sacrifice two Mountains rather than pay this spell's mana cost.") == "", "or who knows");
Check(CostOf("{1}, {T}: Add {W}.", CardZone.Battlefield) == "1" && CostOf("Forestcycling {1}", CardZone.Hand) == "1", "an ability says it");
Check(CostOf("Attack Alice", CardZone.Battlefield) == "", "an attack costs nothing");
FakeObject.Of(bear)["RulesText"] = "Red spells you cast cost {1} less to cast.";
Check(CostOf("Cast", CardZone.Hand) == "", "something on the battlefield makes it cheaper");

// The menu, the stops and the chat.
IGameAction undo = FakeMenuAction("Undo");
FakeObject.Of(game)["GlobalActions"] = FakeList<IGameAction>(
    undo, FakeMenuAction("Turn Off Auto-Yields"), FakeMenuAction("Yield Until Next End Step"), FakeMenuAction("Yield Through This Turn"),
    FakeMenuAction("Something new"));
FakeObject.Of(game)["YieldThroughThisTurnPreferences"] = true;
IGamePlayerYield drawYield = Fake<IGamePlayerYield>(("Phase", GamePhase.Draw));
IGamePlayerYield endYield = Fake<IGamePlayerYield>(("Phase", GamePhase.EndOfTurn));
IGamePlayerYieldsCollection yields = Fake<IGamePlayerYieldsCollection>(("Values", new List<IGamePlayerYield> { drawYield, endYield }));
FakeObject.Of(yields).Methods["get_Item"] = arguments => (GamePhase)arguments[0]! == GamePhase.EndOfTurn ? endYield : drawYield;
FakeObject.Of(game)["GamePlayerYields"] = yields;
IGamePlayerStop drawStop = Fake<IGamePlayerStop>(("Phase", GamePhase.Draw), ("IsSetForNextPlayer", true));
IGamePlayerStopsCollection stops = Fake<IGamePlayerStopsCollection>(("Values", new List<IGamePlayerStop> { drawStop }));

GameInfoT withMenu = new GameReader(game, stops).ReadUpdate()!.Game;
Check(withMenu.Menu.Count == 4 && withMenu.Menu[0] is { Kind: MenuKind.Undo, IsToggle: false }, "the menu has what the client knows");
Check(withMenu.Menu[3] is { Kind: MenuKind.YieldThisTurn, IsToggle: true, IsOn: true }, "and says what is on");
Check(withMenu.Stops[0] is { Phase: Phase.Draw, IsSetOnMine: false, IsSetOnTheirs: true }, "the stops are sent");

Check(RunMenu(new() { Menu = MenuKind.Undo }) is null && sent.Last() == "Undo", "a menu entry is sent");
Check(RunMenu(new() { Menu = MenuKind.Concede }) is not null, "one that is not there is refused");
FakeObject.Of(game)["ActivePlayer"] = opponent;
int sentCount = sent.Count;
Check(RunMenu(new() { Menu = MenuKind.YieldUntilEndStep }) is null && endYield is { IsYieldForNextPlayer: true, IsYieldForLocalPlayer: false }, "pass until the end of their turn");
Check(sent.Count == sentCount, "which is only a mark");
Check(RunStop(isMine: true, isYield: true) is null && drawYield.IsYieldForLocalPlayer && !endYield.IsYieldForNextPlayer, "one mark at a time");
Check(RunStop(isMine: true, isYield: true) is null && !drawYield.IsYieldForLocalPlayer, "again, and it goes away");
Check(RunStop(isMine: false, isYield: false) is null && !drawStop.IsSetForNextPlayer, "a stop is turned off");
RunStop(isMine: true, isYield: true);
Check(RunMenu(new() { Menu = MenuKind.ClearYields }) is null && !drawYield.IsYieldForLocalPlayer && sent.Last() == "Turn Off Auto-Yields", "all the automation is cleared");

FakeObject.Of(game)["Prompt"] = prompt;
Check(Run(new() { Pass = PassMode.ThisTurn }) is null && okAction.SelectedModifiers == ActionModifiers.YieldThroughThisTurn, "OK can pass the turn");
Check(Run(new() { HoldsPriority = true }) is null && okAction.SelectedModifiers == ActionModifiers.RetainPriority, "or keep priority");
Check(Run(new()) is null && okAction.SelectedModifiers == ActionModifiers.None, "and the next one is a plain OK");

List<IChatMessage> logMessages = [Fake<IChatMessage>(("Message", "@PAlice mulligans."))];
IExtendedObservableCollection<IChatMessage> logLines = Fake<IExtendedObservableCollection<IChatMessage>>();
FakeObject.Of(logLines).Items = logMessages;
FakeObject.Of(game)["LogChannel"] = Fake<IGameLogChannel>(("Messages", logLines));
IGameChatChannel chatChannel = Fake<IGameChatChannel>();
List<object?> chatActions = [];
FakeObject.Of(chatChannel).Methods["Process"] = arguments =>
{
    chatActions.Add(arguments[0]);
    return true;
};
FakeObject.Of(game)["ChatChannel"] = chatChannel;
gameReader.ReadUpdate();
logMessages.Add(Fake<IChatMessage>(("Message", "@PAlice plays Island.")));
ulong tableSequence = gameReader.TableSequence;
UpdateT withLine = gameReader.ReadUpdate()!;
Check(withLine.Game is null && withLine.ChatLines.Single() is { IsChat: false, Text: "@PAlice plays Island." }, "only the new line of the log is sent");
Check(gameReader.TableSequence == tableSequence, "and it makes no answer stale");
Check(gameReader.LastSnapshot().ChatLines.Count == 2, "a new client gets them all");
Check(RunMenu(new() { Kind = CommandKind.Chat, Text = "hi\n" }) is null && chatActions.Single() is SendChatMessageAction { Message: "hi" }, "the player writes in the chat");
Check(RunMenu(new() { Kind = CommandKind.Chat, Text = " " }) is not null && chatActions.Count == 1, "but not nothing");

FakeObject.Of(game)["IsReplay"] = true;
Check(Run(new() { ActionId = 0 }) is not null, "nothing is ever sent from a replay");

// Commands come from outside the process: only complete, valid frames are accepted.
byte[] commandFrame = File.ReadAllBytes(args[0]); // Written by tests/core/core_tests.cpp.
CommandT? readCommand = CommandReader.Read(new MemoryStream(commandFrame));
Check(readCommand is { Sequence: 5, CardId: 20 } && readCommand.Targets.Single().TargetIds.SequenceEqual([7, 7, 9]), "a command is read back");
Check(CommandReader.Read(new MemoryStream(commandFrame, 0, commandFrame.Length - 1)) is null, "a client that left half way sent nothing");
Check(IsRejected([255, 255, 255, 255]), "an enormous frame is rejected before it is read");
Check(IsRejected([8, 0, 0, 0, 255, 255, 255, 127, 1, 2, 3, 4]), "garbage is rejected");
Check(IsRejected(ProtocolWriter.ToFrame(new HelloT())), "a message that is not a command is rejected");

// Sideboarding between games: a main deck of 3 Shock and 1 Island, with 2 Negate in the sideboard.
IDeck FakeDeck(Dictionary<string, List<ICardQuantityPair>> regions)
{
    IDeck deck = Fake<IDeck>(("Format", Fake<IPlayFormat>(("MinimumDeckSize", 4), ("MaximumSideboardSize", 2), ("Type", PlayFormatType.Constructed))));
    FakeObject.Of(deck.Format!).Methods["CheckDeckLegality"] = arguments => ((IDeck)arguments[0]!).GetRegionCards(DeckRegion.MainDeck).Sum(pair => pair.Quantity) >= 4;
    FakeObject.Of(deck).Methods["GetRegionCards"] = arguments => regions[((DeckRegion)arguments[0]!).DeckRegionCd].ToArray();
    FakeObject.Of(deck).Methods["Clone"] = _ => FakeDeck(regions.ToDictionary(region => region.Key, region => region.Value.Select(pair => pair.Clone()).ToList()));
    FakeObject.Of(deck).Methods["RemoveCardsFromRegion"] = arguments =>
    {
        var removed = ((IEnumerable<ICardQuantityPair>)arguments[1]!).ToList();
        removed.ForEach(pair => regions[((DeckRegion)arguments[0]!).DeckRegionCd].First(known => known.CatalogId == pair.CatalogId).Quantity -= pair.Quantity);
        return removed;
    };
    FakeObject.Of(deck).Methods["AddCardsToRegion"] = arguments =>
    {
        regions[((DeckRegion)arguments[0]!).DeckRegionCd].AddRange((IEnumerable<ICardQuantityPair>)arguments[1]!);
        return true;
    };
    return deck;
}
ICardQuantityPair FakePair(int catalogId, string name, CardType types, int quantity)
{
    ICardQuantityPair pair = Fake<ICardQuantityPair>(("CatalogId", catalogId), ("Quantity", quantity),
        ("CardDefinition", Fake<ICardDefinition>(("Id", catalogId), ("Name", name), ("Types", types))));
    FakeObject.Of(pair).Methods["Clone"] = _ => FakePair(catalogId, name, types, pair.Quantity);
    return pair;
}
IDeck matchDeck = FakeDeck(new()
{
    ["MainDeck"] = [FakePair(10, "Island", CardType.Land, 1), FakePair(30, "Shock", CardType.Instant, 3)],
    ["Sideboard"] = [FakePair(20, "Negate", CardType.Instant, 2)],
});
IMatch match = Fake<IMatch>(("DeckForSideboarding", matchDeck), ("SideboardingEnds", DateTime.UnixEpoch.AddSeconds(90)),
    ("Status", MatchStatuses.Joined | MatchStatuses.Sideboarding));
SideboardingT sideboarding = SideboardDeck.Read(match);
Check(sideboarding.Cards.Select(card => $"{card.MainCount}+{card.SideboardCount} {card.Name}").SequenceEqual(["0+2 Negate", "3+0 Shock", "1+0 Island"]),
    "the deck is read, with the lands last");
Check(sideboarding is { SecondsLeft: 90, MinimumMain: 4, MaximumSideboard: 2, IsSubmitted: false }, "and what the player has to know");
Check(SideboardDeck.Submit(match, [10, 30, 30, 20]) is null, "a changed deck is sent");
Check(MtgoPlay.SubmittedDeck!.GetRegionCards(DeckRegion.MainDeck).Where(pair => pair.CatalogId == 20).Sum(pair => pair.Quantity) == 1
    && MtgoPlay.SubmittedDeck.GetRegionCards(DeckRegion.Sideboard).Sum(pair => pair.Quantity) == 2, "with the cards where the player wants them");
Check(SideboardDeck.Read(match).Cards.Single(card => card.CatalogId == 30).MainCount == 3, "MTGO's own deck is not touched");
Check(SideboardDeck.Submit(match, [10, 30, 30, 99]) is not null && SideboardDeck.Submit(match, [10, 10, 30, 30]) is not null,
    "a card the player does not have is refused");
Check(SideboardDeck.Submit(match, [10, 30, 30]) is not null, "and so is a deck the format does not allow");
FakeObject.Of(match)["Status"] = MatchStatuses.Joined | MatchStatuses.EventUnderway;
Check(SideboardDeck.Read(match).Cards.Count == 0 && SideboardDeck.Submit(match, [10, 30, 30, 20]) is not null, "during a game nothing can be changed");

Console.WriteLine("OK");

ActionT ReadPrompt(IGameAction gameAction)
{
    FakeObject.Of(game)["Prompt"] = Fake<IGamePrompt>(("Text", "Choose"), ("Options", new Dictionary<ActionType, IList<IGameAction>>
    {
        [ActionType.ChooseOption] = gameAction is ICardWishAction ? [] : [okAction],
        [gameAction.ActionType] = [gameAction],
    }));
    PromptT? readPrompt = gameReader.ReadUpdate()!.Game?.Prompt;
    return readPrompt!.Options.Single(option => option.Name != "OK" || option.OrderedIds.Count > 0);
}

string? Run(CommandT command) => CommandRunner.Run(game, command);

string? RunMenu(CommandT command)
{
    command.Kind = command.Kind == CommandKind.Action ? CommandKind.Menu : command.Kind;
    return GameMenu.Run(game, stops, command);
}

string? RunStop(bool isMine, bool isYield) =>
    GameMenu.Run(game, stops, new() { Kind = CommandKind.Stop, Phase = Phase.Draw, IsMine = isMine, IsYield = isYield });

static IGameAction FakeMenuAction(string name) => Fake<IGameAction>(("Name", name));

static IExtendedObservableCollection<T> FakeList<T>(params T[] items)
    where T : class
{
    IExtendedObservableCollection<T> list = Fake<IExtendedObservableCollection<T>>();
    FakeObject.Of(list).Items = items;
    return list;
}

static bool IsRejected(byte[] frame)
{
    try
    {
        CommandReader.Read(new MemoryStream(frame));
        return false;
    }
    catch (InvalidDataException)
    {
        return true;
    }
}

static TargetChoiceT Targets(int targetSet, params int[] targetIds) => new() { TargetSet = targetSet, TargetIds = [.. targetIds] };

static void GiveAction(IGameCard card, ICardAction cardAction)
{
    object list = DispatchProxy.Create(typeof(IGameCard).GetProperty("Actions")!.PropertyType, typeof(FakeObject));
    FakeObject.Of(list).Items = new List<ICardAction> { cardAction };
    FakeObject.Of(card)["Actions"] = list;
}

string CostOf(string actionName, CardZone zone, string rulesText = "")
{
    IGameCard card = FakeCard(30, "Shock", localPlayer, zone);
    (FakeObject.Of(card)["ManaCost"], FakeObject.Of(card)["RulesText"]) = ("1R", rulesText);
    ICardAction cardAction = FakeCardAction(actionName);
    FakeObject.Of(cardAction)["Card"] = card;
    GiveAction(card, cardAction);
    cards.Add(card);
    string manaCost = gameReader.ReadUpdate()!.Cards.Single(sentCard => sentCard.Id == 30).Actions.Single().ManaCost;
    cards.Remove(card);
    gameReader.ReadUpdate();
    return manaCost;
}

static ICardAction FakeCardAction(string name, params ITargetSet[] targetSets) => Fake<ICardAction>(
    ("Name", name), ("ActionType", ActionType.CardAction), ("Targets", targetSets.ToList()));

// Behaves like MTGO's: a chosen target is no longer legal, and its distributed amount starts at one.
static ITargetSet FakeTargetSet(int minimum, int maximum, List<IGameCard> legalTargets, params (string Name, object Value)[] values)
{
    List<ITargetable> currentTargets = [];
    Dictionary<ITargetable, IDistribution> distributions = [];
    object legal = Fake<IExtendedObservableCollection<ITargetable>>();
    FakeObject.Of(legal).Items = legalTargets.Where(target => !currentTargets.Contains(target));
    object current = Fake<IExtendedObservableCollection<ITargetable>>();
    FakeObject.Of(current).Items = currentTargets;

    ITargetSet targetSet = Fake<ITargetSet>(
        [("MinimumTargets", minimum), ("MaximumTargets", maximum), ("LegalTargets", legal), ("CurrentTargets", current), ("Distributions", distributions), .. values]);
    FakeObject.Of(targetSet).Methods["AddTarget"] = arguments =>
    {
        currentTargets.Add((ITargetable)arguments[0]!);
        distributions[(ITargetable)arguments[0]!] = Fake<IDistribution>(("Value", 1));
        return null;
    };
    FakeObject.Of(targetSet).Methods["RemoveTarget"] = arguments => currentTargets.Remove((ITargetable)arguments[0]!) ? null : throw new InvalidOperationException();
    FakeObject.Of(targetSet).Methods["ModifyTargetValue"] = arguments =>
    {
        FakeObject.Of(distributions[(ITargetable)arguments[0]!])["Value"] = arguments[1]!;
        return null;
    };
    return targetSet;
}

static string DescribeCardAction(ICardAction cardAction)
{
    string modes = string.IsNullOrEmpty(cardAction.ModeChoiceMapping) ? "" : $" mode {cardAction.ModeChoiceMapping}";
    string targets = string.Concat(cardAction.Targets.Select(targetSet => $" [{string.Join(",", targetSet.CurrentTargets
        .Select(target => targetSet.IsDistributedAmongTargets ? $"{target.Id}x{targetSet.Distributions[target].Value}" : $"{target.Id}"))}]"));
    string description = cardAction.Name + modes + targets;
    foreach (ITargetSet targetSet in cardAction.Targets)
    {
        targetSet.CurrentTargets.ToList().ForEach(targetSet.RemoveTarget); // MTGO clears the targets after sending.
    }
    return description;
}

static void Check(bool isTrue, string promise)
{
    if (!isTrue)
    {
        throw new InvalidOperationException($"Broken: {promise}");
    }
}

static T Fake<T>(params (string Name, object Value)[] values)
    where T : class
{
    T fake = DispatchProxy.Create<T, FakeObject>();
    foreach ((string name, object value) in values)
    {
        FakeObject.Of(fake)[name] = value;
    }
    return fake;
}

static IGameCard FakeCard(int id, string name, IGamePlayer owner, CardZone zone) => Fake<IGameCard>(
    ("Id", id), ("Name", name), ("Subtypes", new List<string> { "Elf" }), ("Owner", owner), ("Controller", owner), ("Zone", Fake<ICardZone>(("CardZone", zone), ("Player", owner))));

static ICardZone FakeZone(IEnumerable<IGameCard> cards)
{
    ICardZone cardZone = Fake<ICardZone>();
    FakeObject.Of(cardZone).Cards = cards.ToList();
    return cardZone;
}

/// <summary>Returns the configured value for every property, or the type's default when none was set.</summary>
public class FakeObject : DispatchProxy
{
    private readonly Dictionary<string, object> _values = [];

    public Func<CardZone, IGamePlayer?, ICardZone>? GetCardZone { get; set; }

    public Func<MagicColors, IEnumerable<IManaPoolItem>>? GetItem { get; set; }

    public List<IGameCard>? Cards
    {
        set => Items = value;
    }

    public IEnumerable<object>? Items { get; set; }

    public Dictionary<string, Func<object?[], object?>> Methods { get; } = [];

    public object this[string name]
    {
        set => _values[name] = value;
    }

    public static FakeObject Of(object fake) => (FakeObject)fake;

    protected override object? Invoke(MethodInfo? targetMethod, object?[]? args)
    {
        if (Methods.TryGetValue(targetMethod!.Name, out Func<object?[], object?>? method))
        {
            return method(args!);
        }
        switch (targetMethod.Name)
        {
            case "GetCardZone":
                return GetCardZone!((CardZone)args![0]!, args.Length > 1 ? (IGamePlayer?)args[1] : null);
            case "get_Item" when GetItem is not null:
                return GetItem((MagicColors)args![0]!);
            case "get_Item" when args![0] is int index:
                return Items!.ElementAt(index);
            case "GetEnumerator":
                return Items?.GetEnumerator() ?? throw new NotSupportedException("Operation not supported");
            case "get_Count" when targetMethod.DeclaringType != typeof(IGame):
                return Items?.Count() ?? 0;
            case "CopyTo":
                Items!.ToArray().CopyTo((Array)args![0]!, (int)args[1]!);
                return null;
        }
        if (targetMethod.Name.StartsWith("set_"))
        {
            _values[targetMethod.Name.Replace("set_", "")] = args![0]!;
            return null;
        }
        if (_values.TryGetValue(targetMethod.Name.Replace("get_", ""), out object? value))
        {
            return value is Exception exception ? throw exception : value;
        }
        return targetMethod.ReturnType.IsValueType && targetMethod.ReturnType != typeof(void)
            ? Activator.CreateInstance(targetMethod.ReturnType)
            : null;
    }
}
