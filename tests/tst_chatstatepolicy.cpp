#include "ChatStatePolicy.h"

#include <QtTest>

class ChatStatePolicyTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void firstKeystrokeStartsComposing();
    void repeatedTypingDoesNotRepeatComposing();
    void pauseTimeoutAdvertisesPaused();
    void resumedTypingAdvertisesComposingAgain();
    void clearingComposerAdvertisesActive();
    void emptyComposerDoesNotCreateStateTraffic();
};

void ChatStatePolicyTest::firstKeystrokeStartsComposing()
{
    const auto state = Asteria::chatStateForComposerChange(Asteria::LocalChatState::None, true);
    QVERIFY(state.has_value());
    QCOMPARE(*state, Asteria::LocalChatState::Composing);
}

void ChatStatePolicyTest::repeatedTypingDoesNotRepeatComposing()
{
    QVERIFY(!Asteria::chatStateForComposerChange(
        Asteria::LocalChatState::Composing, true).has_value());
}

void ChatStatePolicyTest::pauseTimeoutAdvertisesPaused()
{
    const auto state = Asteria::chatStateForPauseTimeout(Asteria::LocalChatState::Composing);
    QVERIFY(state.has_value());
    QCOMPARE(*state, Asteria::LocalChatState::Paused);
    QVERIFY(!Asteria::chatStateForPauseTimeout(Asteria::LocalChatState::Paused).has_value());
}

void ChatStatePolicyTest::resumedTypingAdvertisesComposingAgain()
{
    const auto state = Asteria::chatStateForComposerChange(Asteria::LocalChatState::Paused, true);
    QVERIFY(state.has_value());
    QCOMPARE(*state, Asteria::LocalChatState::Composing);
}

void ChatStatePolicyTest::clearingComposerAdvertisesActive()
{
    const auto fromComposing = Asteria::chatStateForComposerChange(
        Asteria::LocalChatState::Composing, false);
    QVERIFY(fromComposing.has_value());
    QCOMPARE(*fromComposing, Asteria::LocalChatState::Active);

    const auto fromPaused = Asteria::chatStateForComposerChange(
        Asteria::LocalChatState::Paused, false);
    QVERIFY(fromPaused.has_value());
    QCOMPARE(*fromPaused, Asteria::LocalChatState::Active);
}

void ChatStatePolicyTest::emptyComposerDoesNotCreateStateTraffic()
{
    QVERIFY(!Asteria::chatStateForComposerChange(Asteria::LocalChatState::None, false).has_value());
    QVERIFY(!Asteria::chatStateForComposerChange(Asteria::LocalChatState::Active, false).has_value());
}

QTEST_GUILESS_MAIN(ChatStatePolicyTest)
#include "tst_chatstatepolicy.moc"
