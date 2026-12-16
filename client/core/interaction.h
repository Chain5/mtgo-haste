#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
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

    // A command whose answer does not come is forgotten after this, and the player can click again.
    static constexpr double AnswerTimeoutSeconds = 2;

    void clickCard(const GameState& gameState, std::int32_t cardId);
    void clickPlayer(std::int32_t targetId);
    void press(const GameState& gameState, std::size_t buttonIndex);
    void pressDefault(const GameState& gameState);
    void cancel();

    // The prompt or a card changed: what was being chosen may not be possible any more, and a command was answered.
    void onTableChanged();
    void onRefused(const std::string& reason);
    void advance(double seconds);

    // The command that is ready, once.
    std::optional<Haste::Protocol::CommandT> takeCommand();

    std::string text(const GameState& gameState) const;
    std::vector<Button> buttons(const GameState& gameState) const;
    bool isLegalTarget(std::int32_t targetId) const;
    int timesChosen(std::int32_t targetId) const;

private:
    // In the order the player goes through them.
    enum class Step { Idle, Action, Confirm, Choice, Modes, Targets };

    void start(std::int32_t cardId, const Haste::Protocol::ActionT& action);
    void proceedTo(Step step);
    void pressMode(std::size_t modeIndex);
    void clickTarget(std::int32_t targetId);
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
    std::optional<Haste::Protocol::CommandT> readyCommand_;
    double answerSeconds_ = 0; // left to wait for the answer to the last command
    std::string notice_;
};

} // namespace haste
