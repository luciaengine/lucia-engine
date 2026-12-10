// The packed entity handle of the engine build: GE_ENTITY_HANDLE_64 selects 64 bits, else 32 bits.
// It matches GameEngine::ECS::EntityId in Engine/Modules/ECS/Include/ECS/Handle.h. All bits set is the null handle.
#if GE_ENTITY_HANDLE_64
global using EntityId = System.UInt64;
#else
global using EntityId = System.UInt32;
#endif
