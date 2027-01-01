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

TEST_F(PreviewGameplayTests, MeshTrianglesAndNestedContactsRebindAcrossIndependentWorlds)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    for (bool mesh : {false, true})
    {
        SCOPED_TRACE(mesh);
        Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
        ECS::World from, to;
        auto populate = [&](ECS::World& scene, Physics::PhysicsWorld& simulation, bool reverse)
        {
            scene.GetSimulationClock().Pause(PauseSource::Editor);
            auto ground = Add(scene, {"floor"}, 0);
            auto actor = Add(scene, {"actor"}, 0);
            if (reverse)
                AddContactBox(scene, simulation, actor, false);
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
                Physics::CompoundShapeDef inner, outer;
                inner.children = {{part, {3, 0, 0}}, {part, {0, 0, 0}}};
                outer.children = {{part, {-3, 0, 0}}, {simulation.CreateShape(inner), {0, 0, 0}}};
                floor.shape = simulation.CreateShape(outer);
            }
            ASSERT_TRUE(floor.shape.IsValid());
            floor.motionType = Physics::MotionType::Static;
            floor.userData = ground.Bits();
            Components::PhysicsBody body{};
            body.initialized = true;
            body.motionType = floor.motionType;
            body.body = simulation.CreateBody(floor);
            scene.AddComponentImmediate(ground, body);
            if (!reverse)
                AddContactBox(scene, simulation, actor, false);
        };
        populate(from, source, false);
        populate(to, target, true);
        std::vector<Physics::ContactState> events;
        target.SetContactCallback([&](const Physics::ContactEvent& e) { events.push_back(e.state); });
        constexpr float step = 1.f / 60;
        source.Step(step);
        if (!CapturePreviewGameplay(from, &source, State, Error))
        {
            ADD_FAILURE() << Error;
            continue;
        }
        const auto packet = nlohmann::json::parse(State.dump());
        ASSERT_FALSE(packet["contacts"].empty());
        auto bad = packet;
        if (mesh)
        {
            bad["contacts"][0]["first"][4][0] = "0";
            EXPECT_FALSE(RestorePreviewGameplay(to, &target, bad, Error));
            bad = packet;
            bad["contacts"][0]["first"][4][1][0] = 81.f;
        }
        else
            bad["contacts"][0]["first"][4] = 99u;
        EXPECT_FALSE(RestorePreviewGameplay(to, &target, bad, Error));
        EXPECT_TRUE(events.empty());
        ASSERT_TRUE(RestorePreviewGameplay(to, &target, packet, Error)) << Error;
        ASSERT_TRUE(CapturePreviewGameplay(to, &target, State, Error)) << Error;
        EXPECT_EQ(State["contacts"][0]["second"], packet["contacts"][0]["first"]);
        target.Step(step);
        ASSERT_FALSE(events.empty());
        for (auto event : events)
            EXPECT_EQ(event, Physics::ContactState::Persist);
    }
}

TEST_F(PreviewGameplayTests, CompoundWarmStartRemapsTwoChildrenAndRejectsBadManifoldsBeforeMutation)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.collisionSteps = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    auto floor = [](ECS::World& world, Physics::PhysicsWorld& simulation, ECS::EntityHandle entity)
    {
        const auto part = simulation.CreateShape(Physics::BoxShapeDef{{.5f, .5f, .5f}});
        Physics::CompoundShapeDef compound;
        // Perpendicular faces avoid Jolt merging coplanar hits into one manifold.
        compound.children = {{part, {0, 0, 0}}, {part, {-.99f, 1, 0}}};
        Physics::BodySettings spawn{};
        spawn.shape = simulation.CreateShape(compound);
        spawn.motionType = Physics::MotionType::Static;
        spawn.userData = entity.Bits();
        Components::PhysicsBody body{};
        body.initialized = true;
        body.motionType = spawn.motionType;
        body.body = simulation.CreateBody(spawn);
        world.AddComponentImmediate(entity, body);
    };
    floor(Source, source, SourceA);
    const auto original = AddContactBox(Source, source, SourceB, false);
    const auto copy = AddContactBox(Target, target, B, false);
    floor(Target, target, A);
    source.SetLinearVelocity(original, Vector3(-.3f, -1, .2f));
    source.SetContactCallback([](const Physics::ContactEvent&) {});
    std::vector<Physics::ContactState> events;
    target.SetContactCallback([&](const Physics::ContactEvent& e) { events.push_back(e.state); });
    constexpr float step = 1.f / 60;
    source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    const auto& pairs = packet.at("contacts");
    ASSERT_EQ(pairs.size(), 2u);
    EXPECT_NE(pairs[0]["first"][4], pairs[1]["first"][4]);
    float impulse = 0;
    for (const auto& pair : pairs)
        for (const auto& point : pair["solver"]["points"])
            impulse += point[2].get<float>();
    EXPECT_GT(impulse, 0.f);

    auto rejects = [&]
    {
        EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
        EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
        EXPECT_EQ(target.GetLinearVelocity(copy).x, 0);
        State = packet;
    };
    State["contacts"][0]["first"][4] = 100u;
    rejects();
    State["contacts"][0]["first"][5][0][1][0] = 4;
    rejects();
    State["contacts"][0]["solver"]["points"][0][2] = -1;
    rejects();
    State["contacts"][0]["solver"]["friction"][0] = 1.e90;
    rejects();
    State["contacts"][0]["solver"]["points"][4] = nullptr;
    rejects();
    State["contacts"][0]["solver"]["step"] = .001;
    rejects();
    State["contacts"][0].erase("solver");
    rejects();
    State["contacts"][0] = pairs[1];
    rejects();

    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, packet, Error)) << Error;
    ASSERT_TRUE(CapturePreviewGameplay(Target, &target, State, Error)) << Error;
    const auto& restored = State.at("contacts");
    ASSERT_EQ(restored.size(), 2u);
    for (const auto& pair : restored)
    {
        const auto& before = pairs[pair.at("second") == pairs[0]["first"] ? 0 : 1];
        EXPECT_EQ(before["first"], pair["second"]);
        const auto& points = pair["solver"]["points"];
        const auto& input = before["solver"]["points"];
        ASSERT_EQ(input.size(), points.size());
        for (size_t i = 0; i < input.size(); ++i)
        {
            EXPECT_EQ(input[i][0], points[i][1]);
            EXPECT_EQ(input[i][1], points[i][0]);
            EXPECT_EQ(input[i][2], points[i][2]);
        }
        EXPECT_EQ(before["solver"]["friction"][0], pair["solver"]["friction"][0]);
        EXPECT_EQ(-before["solver"]["friction"][1].get<float>(), pair["solver"]["friction"][1]);
    }
    target.Step(step);
    ASSERT_EQ(events.size(), 2u);
    for (auto event : events)
        EXPECT_EQ(event, Physics::ContactState::Persist);
    auto pose = target.GetBodyTransform(copy);
    pose.position.Y = 10;
    target.SetBodyTransform(copy, pose, Physics::ActivationMode::Activate);
    target.Step(step);
    target.Step(step);
    ASSERT_EQ(events.size(), 4u);
    EXPECT_EQ(events[2], Physics::ContactState::End);
    EXPECT_EQ(events[3], Physics::ContactState::End);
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

TEST_F(PreviewGameplayTests, SeparatedBodiesDoNotTransferStaleContactEvents)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr);
    AddContactBox(Source, source, SourceA, true, true);
    const auto actor = AddContactBox(Source, source, SourceB, false);
    auto pose = source.GetBodyTransform(actor);
    pose.position.Y = 10;
    source.SetBodyTransform(actor, pose, Physics::ActivationMode::Activate);
    constexpr float step = 1.f / 60;
    source.Step(step);
    std::vector<uint8> separated;
    ASSERT_TRUE(source.SaveSolverState(separated, Physics::SolverStateMask::Bodies | Physics::SolverStateMask::Contacts));

    pose.position.Y = .5;
    source.SetBodyTransform(actor, pose, Physics::ActivationMode::Activate);
    source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    ASSERT_EQ(State["contacts"].size(), 1u);

    // Reproduce a final solver step that no longer contains a cached event.
    ASSERT_TRUE(source.RestoreSolverState(separated));
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    EXPECT_TRUE(State["contacts"].empty());
}

TEST_F(PreviewGameplayTests, LegacyContactsCanSwitchAgainBeforeTheFirstStep)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    AddContactBox(Source, source, SourceA, true, true);
    AddContactBox(Source, source, SourceB, false);
    AddContactBox(Target, target, B, false);
    AddContactBox(Target, target, A, true, true);
    constexpr float step = 1.0f / 60;
    source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    ASSERT_EQ(State["contacts"].size(), 1u);
    State["contacts"][0].erase("solver");
    auto& extensions = State["extensions"];
    extensions.erase(extensions.begin() + 13, extensions.end());

    std::vector<Physics::TriggerEvent> events;
    target.SetTriggerCallback([&](const Physics::TriggerEvent& e) { events.push_back(e); });
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    ASSERT_TRUE(CapturePreviewGameplay(Target, &target, State, Error)) << Error;
    ASSERT_EQ(State["contacts"].size(), 1u);
    EXPECT_FALSE(State["contacts"][0].contains("solver"));
    ASSERT_TRUE(RestorePreviewGameplay(Source, &source, State, Error)) << Error;
    target.Step(step);
    EXPECT_TRUE(events.empty());
    ASSERT_TRUE(CapturePreviewGameplay(Target, &target, State, Error)) << Error;
    ASSERT_EQ(State["contacts"].size(), 1u);
    EXPECT_FALSE(State["contacts"][0].at("solver").at("points").empty());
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

TEST_F(PreviewGameplayTests, WarmStartKeepsAStackCloserToUninterruptedPlayThanClearingImpulses)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.collisionSteps = 1;
    constexpr float step = 1.f / 60;
    constexpr size_t count = 6;
    Physics::PhysicsWorld source(settings, nullptr);
    auto stack = [](ECS::World& world, Physics::PhysicsWorld& simulation, ECS::EntityHandle floor)
    {
        simulation.SetContactCallback([](const Physics::ContactEvent&) {});
        AddContactBox(world, simulation, floor, true);
        std::vector<Physics::BodyHandle> boxes;
        for (size_t i = 0; i < count; ++i)
        {
            Components::SceneEntityTag id{"stack0"};
            id.value[5] = static_cast<char>('0' + i);
            const auto entity = Add(world, id, 0);
            const auto box = AddContactBox(world, simulation, entity, false);
            auto pose = simulation.GetBodyTransform(box);
            pose.position.Y = double(i + 1);
            simulation.SetBodyTransform(box, pose, Physics::ActivationMode::Activate);
            boxes.push_back(box);
        }
        return boxes;
    };
    const auto original = stack(Source, source, SourceA);
    for (int i = 0; i < 80; ++i)
        source.Step(step);
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    ASSERT_EQ(State["contacts"].size(), count);
    source.Step(step);
    auto errorAfterStep = [&](bool cold)
    {
        ECS::World world;
        world.GetSimulationClock().Pause(PauseSource::Editor);
        auto floor = Add(world, {"a"}, 0);
        Add(world, {"b"}, 0);
        Physics::PhysicsWorld simulation(settings, nullptr);
        auto bodies = stack(world, simulation, floor);
        auto packet = nlohmann::json::parse(State.dump());
        if (cold)
            for (auto& pair : packet["contacts"])
            {
                pair["solver"]["friction"] = {0, 0, 0};
                for (auto& point : pair["solver"]["points"])
                    point[2] = 0;
            }
        EXPECT_TRUE(RestorePreviewGameplay(world, &simulation, packet, Error)) << Error;
        simulation.Step(step);
        float error = 0;
        for (size_t i = 0; i < count; ++i)
            error += std::abs(simulation.GetLinearVelocity(bodies[i]).y - source.GetLinearVelocity(original[i]).y);
        return error;
    };
    const auto warm = errorAfterStep(false);
    const auto cold = errorAfterStep(true);
    RecordProperty("warmVerticalVelocityError", std::to_string(warm));
    RecordProperty("coldVerticalVelocityError", std::to_string(cold));
    EXPECT_LT(warm, cold);
}

TEST_F(PreviewGameplayTests, JointWarmStartsRequireMatchingSettingsAndSurviveBodyRemapping)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    for (int kind = 0; kind < 6; ++kind)
    {
        SCOPED_TRACE(kind);
        ECS::World from, to;
        Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
        auto setup = [&](ECS::World& world, Physics::PhysicsWorld& simulation, bool reverse)
        {
            world.GetSimulationClock().Pause(PauseSource::Editor);
            const auto one = Add(world, {"one"}, 0);
            const auto two = Add(world, {"two"}, 0);
            Physics::BodyHandle actor, floor;
            if (reverse)
                floor = AddContactBox(world, simulation, two, true);
            actor = AddContactBox(world, simulation, one, false);
            if (!reverse)
                floor = AddContactBox(world, simulation, two, true);
            auto add = [&](auto joint)
            {
                joint.bodyA = actor;
                joint.bodyB = floor;
                joint.anchorA.Y = joint.anchorB.Y = .5;
                if constexpr (std::is_same_v<decltype(joint), Physics::DistanceConstraintSettings>)
                    joint.anchorB.Y = 0;
                simulation.SetLinearVelocity(actor, Vector3(.3f, -2, .4f));
                simulation.SetAngularVelocity(actor, Vector3(.1f, .4f, .2f));
                return simulation.CreateConstraint(joint);
            };
            switch (kind)
            {
            case 0: return add(Physics::PointConstraintSettings{});
            case 1: return add(Physics::FixedConstraintSettings{});
            case 2: return add(Physics::DistanceConstraintSettings{});
            case 3: return add(Physics::HingeConstraintSettings{});
            case 4: return add(Physics::SliderConstraintSettings{});
            default: return add(Physics::ConeConstraintSettings{});
            }
        };
        const auto a = setup(from, source, false);
        const auto b = setup(to, target, true);
        ASSERT_TRUE(a.IsValid() && b.IsValid());
        source.Step(1.f / 60);
        const auto impulse = source.GetConstraintLinearImpulse(a);
        EXPECT_GT(std::max({std::abs(impulse.x), std::abs(impulse.y), std::abs(impulse.z)}), .01f);
        auto check = [&](const Vector3& expected, float tolerance)
        {
            const auto actual = target.GetConstraintLinearImpulse(b);
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
            EXPECT_NEAR(actual.z, expected.z, tolerance);
        };
        ASSERT_TRUE(CapturePreviewGameplay(from, &source, State, Error)) << Error;
        ASSERT_TRUE(State.contains("joints"));
        auto packet = nlohmann::json::parse(State.dump());
        auto bad = packet;
        bad["joints"][0]["settings"] = "wrong";
        EXPECT_FALSE(RestorePreviewGameplay(to, &target, bad, Error));
        bad = packet;
        bad["joints"][0]["values"][0] = 1.e90;
        EXPECT_FALSE(RestorePreviewGameplay(to, &target, bad, Error));
        if (kind == 2 || kind == 5)
        {
            bad = packet;
            bad["joints"][0]["values"].back() = 9;
            EXPECT_FALSE(RestorePreviewGameplay(to, &target, bad, Error));
        }
        check(Vector3(0, 0, 0), 0);
        ASSERT_TRUE(RestorePreviewGameplay(to, &target, packet, Error)) << Error;
        check(impulse, 0);
        ASSERT_TRUE(CapturePreviewGameplay(to, &target, State, Error)) << Error;
        EXPECT_EQ(State["joints"], packet["joints"]);
        source.Step(1.f / 60);
        target.Step(1.f / 60);
        check(source.GetConstraintLinearImpulse(a), .001f);
    }
}
