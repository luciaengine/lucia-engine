Physics::BodyHandle AddContactBox(ECS::World& world, Physics::PhysicsWorld& simulation, ECS::EntityHandle entity,
                                  bool floor, bool sensor = false)
{
    Physics::BodySettings box{};
    box.shape = simulation.CreateShape(Physics::BoxShapeDef{Vector3(.5f, .5f, .5f)});
    box.motionType = floor ? Physics::MotionType::Static : Physics::MotionType::Dynamic;
    box.position.Y = floor ? 0 : .99;
    box.userData = entity.Bits();
    box.isSensor = sensor;
    box.allowSleep = false;
    Components::PhysicsBody body{};
    body.initialized = true;
    body.motionType = box.motionType;
    body.body = simulation.CreateBody(box);
    world.AddComponentImmediate(entity, body);
    return body.body;
}

TEST_F(PreviewGameplayTests, ActiveCompoundAndTriangleContactsRejectCaptureWithoutLosingLiveEvents)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.collisionSteps = 1;
    for (bool mesh : {false, true})
    {
        SCOPED_TRACE(mesh);
        Physics::PhysicsWorld simulation(settings, nullptr);
        ECS::World scene;
        scene.GetSimulationClock().Pause(PauseSource::Editor);
        auto ground = Add(scene, {"floor"}, 0);
        auto actor = Add(scene, {"actor"}, 0);
        Physics::BodySettings floor{};
        if (mesh)
        {
            Physics::MeshShapeDef triangles;
            triangles.vertices = {{-3, .5f, -3}, {-3, .5f, 3}, {3, .5f, 3}, {3, .5f, -3}};
            triangles.indices = {0, 1, 2, 0, 2, 3};
            floor.shape = simulation.CreateShape(triangles);
        }
        else
        {
            const auto part = simulation.CreateShape(Physics::BoxShapeDef{{.5f, .5f, .5f}});
            Physics::CompoundShapeDef compound;
            compound.children = {{part, {0, 0, 0}}, {part, {2, 0, 0}}};
            floor.shape = simulation.CreateShape(compound);
        }
        ASSERT_TRUE(floor.shape.IsValid());
        floor.motionType = Physics::MotionType::Static;
        floor.userData = ground.Bits();
        Components::PhysicsBody body{};
        body.initialized = true;
        body.motionType = floor.motionType;
        body.body = simulation.CreateBody(floor);
        scene.AddComponentImmediate(ground, body);
        AddContactBox(scene, simulation, actor, false);
        std::vector<Physics::ContactState> events;
        simulation.SetContactCallback([&](const Physics::ContactEvent& e) { events.push_back(e.state); });
        simulation.Step(1.0f / 60);
        ASSERT_FALSE(events.empty());
        EXPECT_FALSE(CapturePreviewGameplay(scene, &simulation, State, Error));
        EXPECT_NE(Error.find("contact"), std::string::npos) << Error;
        events.clear();
        simulation.Step(1.0f / 60);
        EXPECT_NE(std::find(events.begin(), events.end(), Physics::ContactState::Persist), events.end());
    }
}

TEST_F(PreviewGameplayTests, ContactsContinueAcrossReorderedJoltBodiesAndEndOnce)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.collisionSteps = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    AddContactBox(Source, source, SourceA, true);
    AddContactBox(Source, source, SourceB, false);
    const auto actor = AddContactBox(Target, target, B, false);
    const auto ground = AddContactBox(Target, target, A, true);
    constexpr float step = 1.0f / 60;
    source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    ASSERT_EQ(State.at("contacts").size(), 1u);
    EXPECT_EQ(State.at("contacts")[0].at("a"), "a");
    EXPECT_EQ(State.at("contacts")[0].at("b"), "b");
    std::vector<Physics::ContactEvent> events;
    target.SetContactCallback([&](const Physics::ContactEvent& e) { events.push_back(e); });
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    target.ProcessEvents();
    EXPECT_TRUE(events.empty());
    target.Step(step);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].state, Physics::ContactState::Persist);
    EXPECT_EQ(events[0].bodyA, actor);
    EXPECT_EQ(events[0].bodyB, ground);
    EXPECT_EQ(events[0].userDataA, B.Bits());
    EXPECT_EQ(events[0].userDataB, A.Bits());
    auto pose = target.GetBodyTransform(actor);
    pose.position.Y = 10;
    auto separate = [&]
    {
        target.SetBodyTransform(actor, pose, Physics::ActivationMode::Activate);
        target.Step(step);
        target.Step(step);
    };
    separate();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events.back().state, Physics::ContactState::End);
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    separate(); // No first-step manifold on the receiver.
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events.back().state, Physics::ContactState::End);
    EXPECT_EQ(events.back().bodyA, actor);
    EXPECT_LT(events.back().normal.y, -.9f);
    auto malformed = State;
    malformed["contacts"].push_back(State.at("contacts")[0]);
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, malformed, Error));
    malformed = State;
    malformed["contacts"][0]["normal"] = {0, 0, 0};
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, malformed, Error));
    malformed["contacts"][8192] = nullptr;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, malformed, Error));
    EXPECT_EQ(Error, "Incompatible physics contact history.");
    malformed.erase("contacts");
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, malformed, Error));
    EXPECT_GT(target.GetBodyTransform(actor).position.Y, 9.0);
}

TEST_F(PreviewGameplayTests, ContactSensorDoesNotEnterTwiceAndRejectsChangedGeometry)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    AddContactBox(Source, source, SourceA, true, true);
    AddContactBox(Source, source, SourceB, false);
    const auto actor = AddContactBox(Target, target, B, false);
    const auto trigger = AddContactBox(Target, target, A, true, true);
    constexpr float step = 1.0f / 60;
    source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    ASSERT_EQ(State.at("contacts").size(), 1u);
    for (const char* name : {"a", "first", "normal", "point"})
    {
        auto malformed = State;
        malformed["contacts"][0][name] = "unknown";
        EXPECT_FALSE(RestorePreviewGameplay(Target, &target, malformed, Error));
    }
    auto changed = State;
    changed["contacts"][0]["first"][1][0] = 7;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, changed, Error));
    changed = State;
    changed["contacts"][0]["first"][3] = false;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, changed, Error));
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    std::vector<Physics::TriggerEvent> events;
    target.SetTriggerCallback([&](const Physics::TriggerEvent& e) { events.push_back(e); });
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    target.Step(step);
    EXPECT_TRUE(events.empty());
    auto pose = target.GetBodyTransform(actor);
    pose.position.Y = 10;
    target.SetBodyTransform(actor, pose, Physics::ActivationMode::Activate);
    target.Step(step);
    target.Step(step);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_FALSE(events.back().isEntering);
    EXPECT_EQ(events.back().trigger, trigger);
    EXPECT_EQ(events.back().triggerUserData, A.Bits());
    EXPECT_EQ(events.back().otherUserData, B.Bits());
    pose.position.Y = .5;
    target.SetBodyTransform(actor, pose, Physics::ActivationMode::Activate);
    target.Step(step);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_TRUE(events.back().isEntering);
    // Warmup pairs that aren't present on the sender must not suppress a new entry.
    State["contacts"].clear();
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    target.Step(step);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_TRUE(events.back().isEntering);
}
