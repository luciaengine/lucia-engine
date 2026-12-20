#pragma once

#ifdef __cplusplus
namespace GameEngine::TestStartup
{
void InitializeTestTempRoot();

// Every test translation unit includes this before its own static initializers.
// The shared inline variable installs the process root once, independent of Mach-O object order.
inline const bool kTestTempRootInstalled = (InitializeTestTempRoot(), true);
} // namespace GameEngine::TestStartup
#endif
