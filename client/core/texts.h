#pragma once

#include <array>
#include <string>

// Every text of Haste client that the player can see, in one place.
namespace haste::texts {

// Status line, in the prompt box or in the middle of an empty table
inline constexpr const char* WaitingForMtgo = "Waiting for MTGO";
inline constexpr const char* CannotStartPipe = "Cannot start the pipe to MTGO: "; // followed by the error
inline constexpr const char* OnlyOnWindows = "MTGO runs only on Windows. Here, start with: -- --replay=<file.frames>";
inline constexpr const char* CannotRead = "Cannot read "; // followed by the path of the file
inline constexpr const char* Replay = "Replay";
inline constexpr const char* OtherAgentVersion = "The agent in MTGO is of another version: restart MTGO";
inline constexpr const char* MtgoRefused = "MTGO refused it";
inline constexpr const char* NothingSentInRecording = "This is a recording: nothing is sent.";

// The automation that is on, above the prompt
inline constexpr const char* PassingWholeTurn = "Passing the whole turn (5 clears)";
inline constexpr const char* PassingUntilMarkedStep = "Passing until the marked step (5 clears)";
inline constexpr const char* PassingWhenNoPlay = "Passing when there is no play (8)";

// Prompt buttons that Haste adds to MTGO's
inline constexpr const char* AllAttack = "All Attack";
inline constexpr const char* CancelAttacks = "Cancel Attacks";
inline constexpr const char* ReturnToLobby = "Return to Lobby";
inline constexpr const char* BeginSideboard = "Begin Sideboard";

// Prompt buttons and texts while the player uses a card
inline constexpr const char* Choose = "Choose";
inline constexpr const char* GoOn = "Go on";
inline constexpr const char* Done = "Done";
inline constexpr const char* Yes = "Yes";
inline constexpr const char* Cancel = "Cancel";
inline constexpr const char* DoThisInMtgo = "Do this one in MTGO.";
inline constexpr const char* AnswerInMtgo = "Answer this one in MTGO.";
inline constexpr const char* ClickInOrder = "Click the cards in the order you want, the first one first.";
inline constexpr const char* ChooseModeAgain = "Click one again to choose it once more.";

inline std::string stillToAssign(int damage) {
    return "Still to assign: " + std::to_string(damage);
}

// "Lightning Helix: choose", "...: choose 2", "...: choose up to 3"
inline std::string chooseModes(const std::string& cardName, int minimum, int maximum) {
    if (maximum <= 1) {
        return cardName + ": choose";
    }
    return cardName + ": choose" + (minimum == maximum ? " " : " up to ") + std::to_string(maximum);
}

inline std::string targetOwnCard(const std::string& cardName) {
    return "Do you want to target your own " + cardName + "?";
}

inline std::string nowChoose(const std::string& comment) {
    return "Now: " + comment;
}

inline std::string chosenTargets(std::size_t count) {
    return "Chosen: " + std::to_string(count);
}

// total is 0 when the player may assign less than all of it.
inline std::string assignedTargets(std::size_t count, int total) {
    return "Assigned: " + std::to_string(count) + (total > 0 ? " of " + std::to_string(total) : "") + ". Click a target again to add one.";
}

// Title bar
inline constexpr const char* TitleOfGame = "(%s): %s: Vs. %s"; // the players, the format, the opponents
inline constexpr const char* OneOnOne = "1-on-1";
inline constexpr const char* PlayerCount = "%d players";
inline constexpr const char* MatchAndGame = "        Match # %d - Game # %d";
inline constexpr const char* CloseHasteTooltip = "Close Haste. The game goes on in MTGO";
inline constexpr const char* FullScreenTooltip = "Full screen (F11)";
inline constexpr const char* LeaveFullScreenTooltip = "Leave the full screen (F11)";

// Toolbar, under the opponent's panel
inline constexpr const char* MenuTooltip = "Menu";
inline constexpr const char* ChatTooltip = "Chat";
inline constexpr const char* ShortcutsTooltip = "Keyboard shortcuts (F1)";

// The menu
inline constexpr const char* DisplaySettings = "Display Settings:";
inline constexpr const char* RedZoneOpen = "Keep the \"Red Zone\" always open";
inline constexpr const char* ShowStepBar = "Show Phase Ladder";
inline constexpr const char* EnableAnimations = "Enable Animations";
inline constexpr const char* RestoreDefaults = "Restore Defaults";
inline constexpr const char* ViewSideboard = "View Sideboard";
inline constexpr const char* KeyboardShortcuts = "Keyboard Shortcuts";
inline constexpr const char* FullScreen = "Full Screen";
inline constexpr const char* CloseHaste = "Close Haste";

// The chat button's menu
inline constexpr const char* HideChat = "Hide Chat";
inline constexpr const char* HideLog = "Hide Game Log";
inline constexpr const char* IgnoreChat = "Ignore Chat";

// Conceding
inline constexpr const char* ConcedeTitle = "Concede";
inline constexpr const char* ConcedeQuestion = "Do you want to concede this game?";
inline constexpr const char* ConcedeButton = "Concede the game";

// The keyboard shortcuts (F1). A tab separates the key from what it does.
inline constexpr const char* ShortcutsHelp =
    "1 / Space\tOK, pass\n"
    "2\tPass until somebody does something\n"
    "3\tYes\n"
    "4\tNo\n"
    "5\tClear all the automation\n"
    "6\tPass the turn\n"
    "7\tStack abilities automatically, on or off\n"
    "8\tPass when there is no possible play, on or off\n"
    "0\tPass until the next end step\n"
    "Ctrl (hold)\tKeep priority after this action\n"
    "Ctrl + Z\tUndo\n"
    "W (hold)\tA click on a card takes its mana\n"
    "Q (hold)\tThe card under the mouse, as big as it can be\n"
    "Enter\tWrite in the chat\n"
    "Esc\tCancel\n"
    "F1\tThis list\n"
    "F11\tFull screen\n\n"
    "Right click on a card (hold): see it big.   On the table: the menu.\n"
    "Click a step: stop there, above in their turn, below in yours.   Right click: pass until there.";

// The shortcut bar under the hand. A line break splits a label in two lines.
inline constexpr const char* BarFullText = "Full Text\n& Actions";
inline constexpr const char* BarRightClick = "Right\nClick";
inline constexpr const char* BarLargeCard = "Show Large\nCard";
inline constexpr const char* BarAutoMana = "Hold to\nAuto-Mana";
inline constexpr const char* BarOkPass = "OK / Pass\n";
inline constexpr const char* BarPassUntilResponse = "Pass Until\nResponse";
inline constexpr const char* BarYes = "Yes\n";
inline constexpr const char* BarNo = "No\n";
inline constexpr const char* BarClearAutomation = "Clear All\nAutomation";
inline constexpr const char* BarPassTurn = "Pass\nTurn";
inline constexpr const char* BarAutoPass = "Toggle\nAuto-Pass";
inline constexpr const char* BarYieldUntilEnd = "Yield Until\nEnd Step";
inline constexpr const char* BarKeepPriority = "Hold to\nKeep Priority";
inline constexpr const char* HideKeysTooltip = "Hide the keys";
inline constexpr const char* ShowKeysTooltip = "Show the keys";

// The step bar. Both lists follow the order of protocol::Phase, from Untap to Cleanup.
inline constexpr std::array<const char*, 12> StepNames{"Untap", "Upkeep", "Draw", "First Main", "Begin Combat", "Attack",
                                                       "Block", "Damage", "End Combat", "Second Main", "End", "Cleanup"};
inline constexpr std::array<const char*, 12> StepLabels{"Untap", "Upkeep", "Draw", "Main", "Begin Combat", "Attack",
                                                        "Block", "Damage", "End Combat", "Main", "End", "Cleanup"};
inline constexpr const char* TurnOf = "Turn %d: %s"; // the turn, the active player
inline constexpr const char* StepInYourTurn = "%s, your turn"; // the step's name
inline constexpr const char* StepInTheirTurn = "%s, their turn";
inline constexpr const char* StepTooltipHelp = "\nClick: stop here, or not\nRight click: pass until here";
inline constexpr const char* StopsLockedTooltip = "The stops are locked: click to change them again";
inline constexpr const char* LockStopsTooltip = "Lock the stops, so that a click does not change them";

// Piles. PileNames follows the order of PileKind.
inline constexpr std::array<const char*, 5> PileNames{"Graveyard", "Exile", "Revealed", "Command and effects", "Sideboard"};
inline constexpr const char* PileTitle = "%s of %s: %d"; // the pile, its owner, its number of cards
inline constexpr const char* PileRows = "      Row %d of %d, turn the wheel";

// The player's panel
inline constexpr const char* Poison = "Poison ";
inline constexpr const char* Energy = "Energy ";
inline constexpr const char* Dungeons = "Dungeons ";

// Windows and panels
inline constexpr const char* StackTitle = "The Stack";
inline constexpr const char* ChatTitle = "Chat & Game Log";
inline constexpr const char* ChatPlaceholder = "Enter: write to the table";
inline constexpr const char* ChatSend = "SEND";
inline constexpr const char* ChoiceSearchPlaceholder = "Write a part of it. Enter takes the first one";
inline constexpr const char* ChoiceOk = "OK";

// Results, at the end of a game
inline constexpr const char* ResultsTitle = "Results";
inline constexpr const char* Draw = "The game is a draw.";
inline constexpr const char* Wins = " wins!"; // after the names of the winners
inline constexpr const char* BeginSideboarding = "BEGIN SIDEBOARDING";
inline constexpr const char* ReturnToLobbyButton = "RETURN TO LOBBY";

// Sideboarding
inline constexpr const char* ChangeYourDeck = "Change your deck";
inline constexpr const char* YouWonChangeDeck = "You won the game. Change your deck for the next one";
inline constexpr const char* YouLostChangeDeck = "You lost the game. Change your deck for the next one";
inline constexpr const char* MainDeckCount = "Main deck: %d";
inline constexpr const char* SideboardCount = "Sideboard: %d";
inline constexpr const char* UndoChanges = "Undo the changes";
inline constexpr const char* SubmitDeck = "Submit the deck";
inline constexpr const char* DeckSubmitted = "Deck submitted. Waiting for the next game";
inline constexpr const char* SideboardHelp =
    "Click: move a copy to the other side.   Shift + click: move all of them.   Right click (hold) or Q: see it big.";

inline std::string mainDeckTooSmall(int minimum) {
    return "The main deck needs at least " + std::to_string(minimum) + " cards";
}

inline std::string sideboardTooBig(int maximum) {
    return "The sideboard can have at most " + std::to_string(maximum) + " cards";
}

} // namespace haste::texts
