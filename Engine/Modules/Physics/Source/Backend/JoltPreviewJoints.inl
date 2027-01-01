// Jolt 5.7 records the enabled bit followed by the constraint parts' solved
// lambdas. The receiving world supplies the handle, settings and motor targets.
bool JoltPhysicsBackend::Impl::ReadJoints(std::vector<JointSnapshot>& joints, float& step) const
{
    joints.clear();
    step = 0;
    if (constraints.Size() == 0)
        return true;
    if (!kKnownRecorder || constraints.Size() > 4096)
        return false;
    bool valid = true;
    constraints.ForEach([&](GenerationalVector::Handle handle, const ConstraintSlot& slot)
    {
        const auto* joint = slot.constraint.GetPtr();
        if (!joint || !valid)
            return;
        size_t count = 0;
        switch (slot.kind)
        {
        case ConstraintKind::Point: count = 3; break;
        case ConstraintKind::Fixed: count = 6; break; // rotation then position
        case ConstraintKind::Distance: count = 4; break; // impulse and last normal
        case ConstraintKind::Hinge: count = 7; break; // motor, swing, position, limit
        case ConstraintKind::Slider: count = 7; break; // motor, transverse, rotation, limit
        case ConstraintKind::Cone: count = 7; break; // position, angle, last rotation axis
        default:
            valid = false;
            return;
        }
        PreviewSignature signature;
        joint->GetConstraintSettings()->SaveBinaryState(signature);
        signature.Write(slot.disablesCollision);
        signature.Write(joint->GetEnabled());
        auto& row = joints.emplace_back();
        row.Handle = handle;
        row.A = slot.bodyA;
        row.B = slot.bodyB;
        row.Kind = static_cast<uint8>(slot.kind);
        row.HasAxis = slot.kind == ConstraintKind::Distance || slot.kind == ConstraintKind::Cone;
        JPH::StateRecorderImpl saved;
        joint->SaveState(saved);
        saved.Rewind();
        bool enabled = false;
        saved.Read(enabled);
        row.Values.resize(count);
        for (auto& value : row.Values)
        {
            saved.Read(value);
            if (!std::isfinite(value) || std::abs(value) > 1.e12f)
                valid = false;
        }
        size_t size = sizeof(bool) + sizeof(float) * count;
        if (slot.kind == ConstraintKind::Hinge)
        {
            const auto* hinge = static_cast<const JPH::HingeConstraint*>(joint);
            signature.Write(hinge->GetMotorState());
            signature.Write(hinge->GetTargetAngularVelocity());
            signature.Write(hinge->GetTargetAngle());
            size += sizeof(JPH::EMotorState) + 2 * sizeof(float);
        }
        else if (slot.kind == ConstraintKind::Slider)
        {
            const auto* slider = static_cast<const JPH::SliderConstraint*>(joint);
            signature.Write(slider->GetMotorState());
            signature.Write(slider->GetTargetVelocity());
            signature.Write(slider->GetTargetPosition());
            size += sizeof(JPH::EMotorState) + 2 * sizeof(float);
        }
        row.Settings = signature.Value;
        if (saved.IsFailed() || saved.GetData().size() != size || enabled != joint->GetEnabled())
            valid = false;
    });
    if (joints.empty() || !valid)
        return valid;
    JPH::StateRecorderImpl saved;
    physicsSystem.SaveState(saved, JPH::EStateRecorderState::Global);
    saved.Rewind();
    auto mask = JPH::EStateRecorderState::None;
    saved.Read(mask);
    saved.Read(step);
    return !saved.IsFailed() && mask == JPH::EStateRecorderState::Global &&
           std::isfinite(step) && step >= 0 && step <= 1;
}

bool JoltPhysicsBackend::Impl::RestoreJoints(std::span<const JointSnapshot> joints, float step)
{
    if (joints.empty())
        return true;
    // The global step scales warm starts even in a scene with no contacts.
    JPH::StateRecorderImpl global;
    global.Write(JPH::EStateRecorderState::Global);
    global.Write(step);
    global.Write(physicsSystem.GetGravity());
    global.Rewind();
    if (!physicsSystem.RestoreState(global))
        return false;
    for (const auto& row : joints)
    {
        const auto* slot = constraints.Get(row.Handle);
        if (!slot || !slot->constraint || row.Kind != static_cast<uint8>(slot->kind))
            return false;
        JPH::StateRecorderImpl saved;
        saved.Write(slot->constraint->GetEnabled());
        for (float value : row.Values)
            saved.Write(value);
        if (slot->kind == ConstraintKind::Hinge)
        {
            const auto* hinge = static_cast<const JPH::HingeConstraint*>(slot->constraint.GetPtr());
            saved.Write(hinge->GetMotorState());
            saved.Write(hinge->GetTargetAngularVelocity());
            saved.Write(hinge->GetTargetAngle());
        }
        else if (slot->kind == ConstraintKind::Slider)
        {
            const auto* slider = static_cast<const JPH::SliderConstraint*>(slot->constraint.GetPtr());
            saved.Write(slider->GetMotorState());
            saved.Write(slider->GetTargetVelocity());
            saved.Write(slider->GetTargetPosition());
        }
        saved.Rewind();
        slot->constraint->RestoreState(saved);
        if (saved.IsFailed())
            return false;
    }
    return true;
}
