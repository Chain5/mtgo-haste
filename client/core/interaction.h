#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/game_state.h"

namespace haste {

// What the player is doing with the mouse: from a click on a card, through its modes and targets, to the command for the
// agent. It knows nothing about drawing.
class Interaction {
public:
    struct Button {
        std::string text;
        bool isDefault = false;
    };

    // The combat damage a target gets, and whether its two arrows do something.
    struct Damage {
        int amount = 0;
        bool canDecrease = false;
        bool canIncrease = false;

        bool operator==(const Damage&) const = default;
    };

    // What a click on a card is for: its only action, the list of them even if it is one, or its mana at once.
    enum class Click { Use, List, Mana };

    // A command whose answer does not come is forgotten after this, and the player can click again.
    static constexpr double AnswerTimeoutSeconds = 2;

    void clickCard(const GameState& gameState, std::int32_t cardId, Click click = Click::Use);
    void clickPlayer(std::int32_t targetId);
    // One more or one less on this target, if its arrow does something.
    void changeDamage(std::int32_t targetId, int change);
    void press(const GameState& gameState, std::size_t buttonIndex);
    void pressDefault(const GameState& gameState);
    // The button with this text, if there is one: "Yes", "No".
    void pressNamed(const GameState& gameState, std::string_view text);
    void cancel();

    // The prompt or a card changed: what was being chosen may not be possible any more, and a command was answered.
    void onTableChanged(const GameState& gameState);
    void onRefused(const std::string& reason);
    void advance(double seconds);

    // The command that is ready, once.
    std::optional<Haste::Protocol::CommandT> takeCommand();

    std::string text(const GameState& gameState) const;
    std::vector<Button> buttons(const GameState& gameState) const;
    // A command has left and MTGO has not answered yet: until then, clicks start nothing.
    bool isWaiting() const { return answerSeconds_ > 0; }
    bool isWaitingFor(std::int32_t cardId) const { return isWaiting() && cardId == sentCardId_; }
    bool isLegalTarget(std::int32_t targetId) const;
    int timesChosen(std::int32_t targetId) const;
    // Nothing when the player is not dividing combat damage, or not on this target.
    std::optional<Damage> damageOn(std::int32_t targetId) const;
    bool isIdle() const { return step_ == Step::Idle; }
    bool isChoosingTargets() const { return step_ == Step::Targets; }

private:
    // In the order the player goes through them.
    enum class Step { Idle, Action, Confirm, Choice, Modes, Targets };

    void start(std::int32_t cardId, const Haste::Protocol::ActionT& action);
    void proceedTo(Step step);
    void pressMode(std::size_t modeIndex);
    void clickTarget(std::int32_t targetId);
    int unassignedDamage() const;
    void finishTargetSet();
    bool isModeChosen(int mode) const;
    bool canFinishModes() const;
    bool canFinishTargetSet() const;
    const Haste::Protocol::TargetSetT& targetSet() const { return *action_.target_sets[targetSetIndex_]; }

    Step step_ = Step::Idle;
    std::vector<Haste::Protocol::ActionT> menu_; // of the clicked card
    std::int32_t cardId_ = 0;
    std::string cardName_;
    Haste::Protocol::ActionT action_;
    Haste::Protocol::CommandT command_;
    std::size_t targetSetIndex_ = 0;
    std::vector<std::int32_t> chosenTargetIds_;
    // The combat damage to divide now, if any: as MTGO proposes, and as the player wants.
    std::vector<Haste::Protocol::DamageShareT> offeredDamage_;
    std::vector<Haste::Protocol::DamageShareT> damage_;
    std::optional<Haste::Protocol::CommandT> readyCommand_;
    std::int32_t sentCardId_ = 0; // of the last command
    double answerSeconds_ = 0; // left to wait for the answer to the last command
    std::string notice_;
};

} // namespace haste
