#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/game/game_state.h"

namespace haste {

// Tracks what the player is doing with the mouse, from a click on a card through its modes and targets to the command
// for the agent. It knows nothing about rendering.
class Interaction {
public:
    struct Button {
        std::string text;
        bool isDefault = false;
    };

    // The combat damage assigned to a target, and whether each of its two arrows is enabled.
    struct Damage {
        int amount = 0;
        bool canDecrease = false;
        bool canIncrease = false;

        bool operator==(const Damage&) const = default;
    };

    // What a click on a card does: use its only action, open its action list even if it has only one, or use its mana
    // ability directly.
    enum class Click { Use, List, Mana };

    // If a command gets no answer within this time, it is forgotten and the player can click again.
    static constexpr double AnswerTimeoutSeconds = 2;

    void clickCard(const GameState& gameState, std::int32_t cardId, Click click = Click::Use);
    void clickPlayer(std::int32_t targetId);
    // Answers listedChoice(): the index of the chosen item, or the number itself.
    void choose(std::int32_t choice);
    // Adds or removes one point of damage on this target, if the matching arrow is enabled.
    void changeDamage(std::int32_t targetId, int change);
    void press(const GameState& gameState, std::size_t buttonIndex);
    void pressDefault(const GameState& gameState);
    // Presses the button with this text, such as "Yes" or "No", if there is one.
    void pressNamed(const GameState& gameState, std::string_view text);
    void cancel();

    // Call when the prompt or a card changes: the current choice may no longer be possible, and the last command has
    // been answered.
    void onTableChanged(const GameState& gameState);
    void onRefused(const std::string& reason);
    void advance(double seconds);

    // Returns the ready command, only once.
    std::optional<Haste::Protocol::CommandT> takeCommand();

    std::string text(const GameState& gameState) const;
    std::vector<Button> buttons(const GameState& gameState) const;
    // A command was sent and MTGO has not answered yet. Until it does, clicks start nothing.
    bool isWaiting() const { return answerSeconds_ > 0; }
    bool isWaitingFor(std::int32_t cardId) const { return isWaiting() && cardId == sentCardId_; }
    // A card clicked while waiting for MTGO: the click runs when MTGO answers.
    bool isQueued(std::int32_t cardId) const;
    bool isLegalTarget(std::int32_t targetId) const;
    int timesChosen(std::int32_t targetId) const;
    // Empty when the player is not dividing combat damage, or this target is not part of the division.
    std::optional<Damage> damageOn(std::int32_t targetId) const;
    // The 1-based position of this card in the order the player is choosing. 0 if the card is not being ordered.
    int orderOf(std::int32_t cardId) const;
    // The action whose choice does not fit in buttons: too many options, card names, or a number. Null when the player
    // is not making such a choice.
    const Haste::Protocol::ActionT* listedChoice() const;
    bool isIdle() const { return step_ == Step::Idle; }
    bool isChoosingTargets() const { return step_ == Step::Targets; }

private:
    // In the order the player goes through them.
    enum class Step { Idle, Action, Confirm, Choice, Modes, Targets };

    void start(std::int32_t cardId, const Haste::Protocol::ActionT& action);
    void proceedTo(Step step);
    void pressMode(std::size_t modeIndex);
    void clickTarget(const GameState* gameState, std::int32_t targetId);
    void finishIfFull();
    void pickInOrder(std::int32_t cardId);
    bool canAddMode(const Haste::Protocol::ModeT& mode) const;
    int unassignedDamage() const;
    void finishTargetSet();
    bool canFinishModes() const;
    bool canFinishTargetSet() const;
    const Haste::Protocol::TargetSetT& targetSet() const { return *action_.target_sets[neededSets_[neededSetIndex_]]; }

    Step step_ = Step::Idle;
    std::vector<Haste::Protocol::ActionT> menu_; // actions of the clicked card
    std::int32_t cardId_ = 0;
    std::string cardName_;
    Haste::Protocol::ActionT action_;
    Haste::Protocol::CommandT command_;
    // Indexes into action_.target_sets: the sets common to all modes, then those of each chosen mode, repeated if a
    // mode was chosen more than once.
    std::vector<std::size_t> neededSets_;
    std::size_t neededSetIndex_ = 0;
    std::vector<std::int32_t> chosenTargetIds_;
    std::string ownTargetName_; // set while the player must confirm targeting their own card
    // The combat damage being divided, if any: as MTGO proposed it, and as the player has changed it.
    std::vector<Haste::Protocol::DamageShareT> offeredDamage_;
    std::vector<Haste::Protocol::DamageShareT> damage_;
    // The cards being ordered, if any: as MTGO proposed them, and as the player has reordered them.
    std::vector<std::int32_t> offeredOrder_;
    std::vector<std::int32_t> order_;
    std::size_t pickedCount_ = 0; // how many cards at the start of order_ the player has clicked
    std::optional<Haste::Protocol::CommandT> readyCommand_;
    std::int32_t sentCardId_ = 0; // card of the last command sent
    double answerSeconds_ = 0; // time left to wait for the answer to the last command
    std::string notice_;

    struct QueueClick {
        std::int32_t cardId;
        Click click;
    };
    static constexpr std::size_t MaxQueueClicks = 4;
    // A second click on the same card within this time is a double click, not a second action: without this,
    // a double click on a land would tap it and untap it.
    static constexpr double DoubleClickSeconds = 0.25;

    void useCard(const GameState& gameState, std::int32_t cardId, Click click);

    std::deque<QueueClick> queuedClicks_; // clicks made while waiting, run one per answer
    std::int32_t lastClickedId_ = 0;
    double secondsSinceClick_ = DoubleClickSeconds;
};

} // namespace haste
