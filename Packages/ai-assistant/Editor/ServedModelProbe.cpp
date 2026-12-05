#include "ServedModelProbe.h"

#include "AgentSessionState.h"
#include "AiAssistantSettings.h"
#include "Providers/CancelToken.h"
#include "Providers/OpenAiCompatibleProvider.h"

#include "JobSystem/WorkStealingThreadPool.h"

#if defined(__EMSCRIPTEN__)
#include "AiAssistantPanelService.h"
#include "JobSystem/JobChannel.h"
#endif

#include <string>
#include <utility>

namespace GameEngine
{
ServedModelProbe::ServedModelProbe(JobSystem::WorkStealingThreadPool& jobs) : m_Jobs(jobs)
{
}

ServedModelProbe::~ServedModelProbe()
{
    if (m_Cancel)
        m_Cancel->Cancel();
}

void ServedModelProbe::Ask(std::string_view providerId)
{
    const std::shared_ptr<OpenAiCompatibleProvider> provider =
        std::dynamic_pointer_cast<OpenAiCompatibleProvider>(AgentSessionState::Get().Provider(providerId));
    if (!provider)
        return;
    if (m_Cancel)
        m_Cancel->Cancel();
    m_Cancel = std::make_shared<CancelToken>();
    auto probe = [provider, cancel = m_Cancel, id = std::string(providerId)] {
        if (cancel->IsCancelled())
            return;
        OpenAiCompatibleProvider::ServedModel served = provider->ReadServedModel(*cancel);
        if (!cancel->IsCancelled() && !served.Name.empty())
            AiAssistantSettings::SetServedModel(id, served);
    };
#if defined(__EMSCRIPTEN__)
    if (auto* requests = AiAssistantPanelService::BrowserRequests())
        (void)requests->Submit(std::move(probe));
#else
    m_Jobs.EnqueueWork(std::move(probe), JobSystem::JobPriority::Background);
#endif
}
} // namespace GameEngine
