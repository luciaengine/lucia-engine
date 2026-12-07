#pragma once

// Sets an environment variable for one scope and restores the previous state on every exit path.
// The environment is process-wide: an override that a test does not restore leaks into later tests.

#include <cstdlib>
#include <string>

namespace GameEngine::TestSupport
{

class ScopedEnvVar
{
public:
    /// A null value removes the variable for the scope.
    ScopedEnvVar(const char* name, const char* value) : m_Name(name)
    {
        if (const char* existing = std::getenv(name))
        {
            m_Had = true;
            m_Previous = existing;
        }
        Set(value);
    }
    ~ScopedEnvVar() { Set(m_Had ? m_Previous.c_str() : nullptr); }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    void Set(const char* value) const
    {
#if defined(_WIN32)
        _putenv_s(m_Name, value ? value : "");
#else
        if (value)
            setenv(m_Name, value, 1);
        else
            unsetenv(m_Name);
#endif
    }

    const char* m_Name;
    bool m_Had = false;
    std::string m_Previous;
};

} // namespace GameEngine::TestSupport
