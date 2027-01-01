#include "PlayerApplication.h"

#include <gtest/gtest.h>

namespace GameEngine
{
namespace
{
class TestPlayer final : public PlayerApplication
{
public:
    using PlayerApplication::PlayerApplication;
    using PlayerApplication::HasInputFocus;
};

TEST(PlayerApplication, AGameHasNoInputFocusBeforeWindowCreation)
{
    const TestPlayer player(ApplicationConfig{}, GameConfig{});
    EXPECT_FALSE(player.HasInputFocus());
}
}
}
