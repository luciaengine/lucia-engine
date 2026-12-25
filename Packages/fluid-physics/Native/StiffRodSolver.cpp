#include "StiffRodSolver.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::FluidPhysics
{
namespace
{

using Mat6 = std::array<double, 36>;
using Vec6 = std::array<double, 6>;
using Mat3 = std::array<double, 9>;

constexpr double kPivotEps = 1.0e-14;

Mat6 ZeroMat6()
{
    Mat6 m{};
    m.fill(0.0);
    return m;
}

Vec6 ZeroVec6()
{
    Vec6 v{};
    v.fill(0.0);
    return v;
}

double& At6(Mat6& m, int r, int c)
{
    return m[static_cast<std::size_t>(r * 6 + c)];
}

double At6(const Mat6& m, int r, int c)
{
    return m[static_cast<std::size_t>(r * 6 + c)];
}

double& At3(Mat3& m, int r, int c)
{
    return m[static_cast<std::size_t>(r * 3 + c)];
}

double At3(const Mat3& m, int r, int c)
{
    return m[static_cast<std::size_t>(r * 3 + c)];
}

Mat3 QuatToMat3(const Mathematics::Quaternion& q)
{
    const glm::quat gq = glm::normalize(q.GetGLM());
    const glm::mat3 gm = glm::mat3_cast(gq);
    Mat3 out{};
    for (int r = 0; r < 3; ++r)
    {
        for (int c = 0; c < 3; ++c)
        {
            // GLM is column-major: gm[col][row].
            At3(out, r, c) = static_cast<double>(gm[c][r]);
        }
    }
    return out;
}

Mat3 Transpose3(const Mat3& m)
{
    Mat3 out{};
    for (int r = 0; r < 3; ++r)
    {
        for (int c = 0; c < 3; ++c)
        {
            At3(out, r, c) = At3(m, c, r);
        }
    }
    return out;
}

Mat3 Mul3(const Mat3& a, const Mat3& b)
{
    Mat3 out{};
    for (int r = 0; r < 3; ++r)
    {
        for (int c = 0; c < 3; ++c)
        {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k)
            {
                sum += At3(a, r, k) * At3(b, k, c);
            }
            At3(out, r, c) = sum;
        }
    }
    return out;
}

Mat3 Skew3(const Mathematics::Vector3& v)
{
    const double x = static_cast<double>(v.x);
    const double y = static_cast<double>(v.y);
    const double z = static_cast<double>(v.z);
    Mat3 out{};
    At3(out, 0, 0) = 0.0;  At3(out, 0, 1) = -z;   At3(out, 0, 2) = y;
    At3(out, 1, 0) = z;    At3(out, 1, 1) = 0.0;  At3(out, 1, 2) = -x;
    At3(out, 2, 0) = -y;   At3(out, 2, 1) = x;    At3(out, 2, 2) = 0.0;
    return out;
}

Mat6 Transpose6(const Mat6& m)
{
    Mat6 out{};
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 6; ++c)
        {
            At6(out, r, c) = At6(m, c, r);
        }
    }
    return out;
}

Mat6 Mul6(const Mat6& a, const Mat6& b)
{
    Mat6 out{};
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 6; ++c)
        {
            double sum = 0.0;
            for (int k = 0; k < 6; ++k)
            {
                sum += At6(a, r, k) * At6(b, k, c);
            }
            At6(out, r, c) = sum;
        }
    }
    return out;
}

Vec6 Mul6Vec(const Mat6& m, const Vec6& v)
{
    Vec6 out{};
    for (int r = 0; r < 6; ++r)
    {
        double sum = 0.0;
        for (int c = 0; c < 6; ++c)
        {
            sum += At6(m, r, c) * v[static_cast<std::size_t>(c)];
        }
        out[static_cast<std::size_t>(r)] = sum;
    }
    return out;
}

void AddWeightedJtJ(Mat6& target, const Mat6& jLeft, const Vec6& diagK, const Mat6& jRight)
{
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 6; ++c)
        {
            double sum = 0.0;
            for (int k = 0; k < 6; ++k)
            {
                sum += At6(jLeft, k, r) * diagK[static_cast<std::size_t>(k)] * At6(jRight, k, c);
            }
            At6(target, r, c) += sum;
        }
    }
}

void AddWeightedJtVec(Vec6& target, const Mat6& j, const Vec6& diagK, const Vec6& residual)
{
    for (int r = 0; r < 6; ++r)
    {
        double sum = 0.0;
        for (int k = 0; k < 6; ++k)
        {
            sum += At6(j, k, r) * diagK[static_cast<std::size_t>(k)] * residual[static_cast<std::size_t>(k)];
        }
        target[static_cast<std::size_t>(r)] += sum;
    }
}

bool Invert6(const Mat6& input, Mat6& outInv)
{
    double aug[6][12]{};
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 6; ++c)
        {
            aug[r][c] = At6(input, r, c);
            aug[r][c + 6] = (r == c) ? 1.0 : 0.0;
        }
    }

    for (int col = 0; col < 6; ++col)
    {
        int pivotRow = col;
        double maxAbs = std::abs(aug[col][col]);
        for (int r = col + 1; r < 6; ++r)
        {
            const double val = std::abs(aug[r][col]);
            if (val > maxAbs)
            {
                maxAbs = val;
                pivotRow = r;
            }
        }
        if (maxAbs < kPivotEps)
        {
            return false;
        }
        if (pivotRow != col)
        {
            for (int c = 0; c < 12; ++c)
            {
                std::swap(aug[col][c], aug[pivotRow][c]);
            }
        }
        const double invPivot = 1.0 / aug[col][col];
        for (int c = 0; c < 12; ++c)
        {
            aug[col][c] *= invPivot;
        }
        for (int r = 0; r < 6; ++r)
        {
            if (r == col) continue;
            const double factor = aug[r][col];
            for (int c = 0; c < 12; ++c)
            {
                aug[r][c] -= factor * aug[col][c];
            }
        }
    }

    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 6; ++c)
        {
            At6(outInv, r, c) = aug[r][c + 6];
        }
    }
    return true;
}

Mathematics::Vector3 LogQuaternion(const Mathematics::Quaternion& qInput)
{
    glm::quat q = glm::normalize(qInput.GetGLM());
    if (q.w < 0.0f)
    {
        q = -q;
    }
    const glm::vec3 v(q.x, q.y, q.z);
    const float vLen = glm::length(v);
    if (vLen < 1.0e-7f)
    {
        return Mathematics::Vector3{2.0f * v.x, 2.0f * v.y, 2.0f * v.z};
    }
    const float angle = 2.0f * std::atan2(vLen, q.w);
    const glm::vec3 axis = v / vLen;
    return Mathematics::Vector3{axis.x * angle, axis.y * angle, axis.z * angle};
}

Mathematics::Vector3 ClampVecLen(const Mathematics::Vector3& v, float maxLen)
{
    const float lenSq = v.LengthSquared();
    if (lenSq <= maxLen * maxLen || lenSq < 1.0e-12f)
    {
        return v;
    }
    return v * (maxLen / std::sqrt(lenSq));
}

} // namespace

StiffRodSolver::StiffRodSolver(const RodSolverParameters& params)
{
    SetParameters(params);
}

void StiffRodSolver::SetParameters(const RodSolverParameters& params)
{
    m_Params = params;
    m_Params.NewtonIterations = std::max(m_Params.NewtonIterations, 1);
    m_Params.MinCompliance = std::max(m_Params.MinCompliance, 1.0e-10f);
    m_Params.LinearDamping = std::clamp(m_Params.LinearDamping, 0.0f, 1.0f);
    m_Params.AngularDamping = std::clamp(m_Params.AngularDamping, 0.0f, 1.0f);
    m_Params.MaxLinearStep = std::max(m_Params.MaxLinearStep, 1.0e-3f);
    m_Params.MaxAngularStep = std::max(m_Params.MaxAngularStep, 1.0e-3f);
}

void StiffRodSolver::Clear()
{
    m_Segments.clear();
    m_TopoOrder.clear();
    m_Children.clear();
    m_TopologyValid = true;
    m_LastNewtonIterations = 0;
}

int StiffRodSolver::AddSegment(const RodSegment& segment)
{
    const int idx = static_cast<int>(m_Segments.size());
    RodSegment copy = segment;
    copy.Mass = std::max(copy.Mass, 1.0e-5f);
    copy.LocalInertia = Mathematics::Vector3{
        std::max(copy.LocalInertia.x, 1.0e-6f),
        std::max(copy.LocalInertia.y, 1.0e-6f),
        std::max(copy.LocalInertia.z, 1.0e-6f)};
    copy.Orientation = copy.Orientation.Normalized();
    copy.RestRelativeOrientation = copy.RestRelativeOrientation.Normalized();
    copy.PrevPosition = copy.Position;
    copy.PrevOrientation = copy.Orientation;
    copy.PredictedPosition = copy.Position;
    copy.PredictedOrientation = copy.Orientation;
    m_Segments.push_back(copy);
    BuildTopology();
    return idx;
}

void StiffRodSolver::BuildCantileverChain(int segmentCount,
                                          float segmentLength,
                                          const Mathematics::Vector3& rootPosition,
                                          const Mathematics::Vector3& direction,
                                          float segmentMass,
                                          float stretchCompliance,
                                          float bendCompliance,
                                          float twistCompliance)
{
    Clear();
    const int count = std::max(segmentCount, 1);
    const Mathematics::Vector3 dir = direction.NormalizeOr(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const float halfLen = segmentLength * 0.5f;

    // Align local +Y axis with dir.
    const Mathematics::Vector3 up{0.0f, 1.0f, 0.0f};
    const float dot = std::clamp(Mathematics::Vector3::Dot(up, dir), -1.0f, 1.0f);
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    if (dot < -0.9999f)
    {
        rot = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{0.0f, 0.0f, 1.0f}, 3.14159265f);
    }
    else if (dot < 0.9999f)
    {
        const Mathematics::Vector3 axis = Mathematics::Vector3::Cross(up, dir).Normalize();
        rot = Mathematics::Quaternion::FromAxisAngle(axis, std::acos(dot));
    }

    const float iPerp = std::max(1.0e-4f, (1.0f / 12.0f) * segmentMass * segmentLength * segmentLength);
    const float iTwist = std::max(1.0e-4f, 0.5f * segmentMass * 0.04f * 0.04f);

    for (int i = 0; i < count; ++i)
    {
        RodSegment seg;
        seg.ParentIndex = i - 1;
        seg.Position = rootPosition + dir * (static_cast<float>(i) * segmentLength);
        seg.Orientation = rot;
        seg.Mass = segmentMass;
        seg.LocalInertia = Mathematics::Vector3{iPerp, iTwist, iPerp};
        seg.Length = segmentLength;
        seg.Radius = 0.04f;
        seg.Kinematic = (i == 0);
        seg.ParentAnchor = Mathematics::Vector3{0.0f, halfLen, 0.0f};
        seg.ChildAnchor = Mathematics::Vector3{0.0f, -halfLen, 0.0f};
        seg.RestRelativeOrientation = Mathematics::Quaternion::Identity();
        seg.StretchCompliance = stretchCompliance;
        seg.BendCompliance = bendCompliance;
        seg.TwistCompliance = twistCompliance;
        seg.PrevPosition = seg.Position;
        seg.PrevOrientation = seg.Orientation;
        seg.PredictedPosition = seg.Position;
        seg.PredictedOrientation = seg.Orientation;
        m_Segments.push_back(seg);
    }

    BuildTopology();
}

bool StiffRodSolver::BuildTopology()
{
    const int n = static_cast<int>(m_Segments.size());
    m_TopoOrder.clear();
    m_Children.assign(static_cast<std::size_t>(n), {});
    m_TopologyValid = true;

    if (n == 0)
    {
        return true;
    }

    std::vector<int> inDegree(static_cast<std::size_t>(n), 0);
    for (int i = 0; i < n; ++i)
    {
        const int p = m_Segments[static_cast<std::size_t>(i)].ParentIndex;
        if (p == -1)
        {
            continue;
        }
        if (p < 0 || p >= n || p == i)
        {
            m_TopologyValid = false;
            return false;
        }
        m_Children[static_cast<std::size_t>(p)].push_back(i);
        inDegree[static_cast<std::size_t>(i)] = 1;
    }

    // Kahn's algorithm validates acyclicity and builds parent-before-child ordering.
    std::vector<int> queue;
    queue.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
    {
        if (inDegree[static_cast<std::size_t>(i)] == 0)
        {
            queue.push_back(i);
        }
    }

    std::size_t head = 0;
    while (head < queue.size())
    {
        const int u = queue[head++];
        m_TopoOrder.push_back(u);
        for (int c : m_Children[static_cast<std::size_t>(u)])
        {
            queue.push_back(c);
        }
    }

    if (static_cast<int>(m_TopoOrder.size()) != n)
    {
        m_TopologyValid = false;
        m_TopoOrder.clear();
        return false;
    }

    return true;
}

Mathematics::Quaternion StiffRodSolver::ApplyRotationDelta(const Mathematics::Quaternion& q,
                                                           const Mathematics::Vector3& deltaWorld)
{
    const float angle = deltaWorld.Length();
    if (angle < 1.0e-8f)
    {
        return q.Normalized();
    }
    const Mathematics::Vector3 axis = deltaWorld * (1.0f / angle);
    const Mathematics::Quaternion dq = Mathematics::Quaternion::FromAxisAngle(axis, angle);
    return (dq * q).Normalized();
}

Mathematics::Vector3 StiffRodSolver::ComputeRotationError(const Mathematics::Quaternion& parentQ,
                                                          const Mathematics::Quaternion& restRelQ,
                                                          const Mathematics::Quaternion& childQ)
{
    const Mathematics::Quaternion targetQ = (parentQ * restRelQ).Normalized();
    glm::quat err = glm::normalize(glm::conjugate(targetQ.GetGLM()) * childQ.GetGLM());
    if (err.w < 0.0f)
    {
        err = -err;
    }
    return Mathematics::Vector3{2.0f * err.x, 2.0f * err.y, 2.0f * err.z};
}

bool StiffRodSolver::AssembleNewtonSystem(float dt, RodLinearSystem& outSystem) const
{
    if (!m_TopologyValid || dt <= 0.0f)
    {
        return false;
    }

    const std::size_t n = m_Segments.size();
    const double dtSq = static_cast<double>(dt) * static_cast<double>(dt);

    outSystem.DiagBlocks.assign(n, ZeroMat6());
    outSystem.ParentChildBlocks.assign(n, ZeroMat6());
    outSystem.Rhs.assign(n, ZeroVec6());
    outSystem.Parents.assign(n, -1);
    outSystem.Fixed.assign(n, false);
    outSystem.TopoOrder = m_TopoOrder;

    // 1. Inertial term: M (x - x_pred) gradient and M Hessian diagonal.
    for (std::size_t i = 0; i < n; ++i)
    {
        const RodSegment& seg = m_Segments[i];
        outSystem.Parents[i] = seg.ParentIndex;
        outSystem.Fixed[i] = seg.Kinematic;

        Mat6& h = outSystem.DiagBlocks[i];
        Vec6& b = outSystem.Rhs[i];

        const double m = static_cast<double>(seg.Mass);
        At6(h, 0, 0) = m;
        At6(h, 1, 1) = m;
        At6(h, 2, 2) = m;

        const Mat3 rot = QuatToMat3(seg.Orientation);
        const Mat3 rotT = Transpose3(rot);
        Mat3 localI{};
        At3(localI, 0, 0) = static_cast<double>(seg.LocalInertia.x);
        At3(localI, 1, 1) = static_cast<double>(seg.LocalInertia.y);
        At3(localI, 2, 2) = static_cast<double>(seg.LocalInertia.z);
        const Mat3 worldI = Mul3(Mul3(rot, localI), rotT);

        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
            {
                At6(h, r + 3, c + 3) = At3(worldI, r, c);
            }
        }

        const Mathematics::Vector3 dp = seg.Position - seg.PredictedPosition;
        const Mathematics::Quaternion qDiff = (seg.Orientation * seg.PredictedOrientation.Conjugated()).Normalized();
        const Mathematics::Vector3 dTheta = LogQuaternion(qDiff);

        b[0] = -m * static_cast<double>(dp.x);
        b[1] = -m * static_cast<double>(dp.y);
        b[2] = -m * static_cast<double>(dp.z);

        for (int r = 0; r < 3; ++r)
        {
            b[static_cast<std::size_t>(r + 3)] = -(
                At3(worldI, r, 0) * static_cast<double>(dTheta.x) +
                At3(worldI, r, 1) * static_cast<double>(dTheta.y) +
                At3(worldI, r, 2) * static_cast<double>(dTheta.z));
        }
    }

    // 2. Compliant 6D stretch/bend/twist joint terms.
    for (std::size_t c = 0; c < n; ++c)
    {
        const RodSegment& child = m_Segments[c];
        if (child.ParentIndex < 0)
        {
            continue;
        }
        const std::size_t p = static_cast<std::size_t>(child.ParentIndex);
        const RodSegment& parent = m_Segments[p];

        const double alphaStretch = static_cast<double>(std::max(child.StretchCompliance, m_Params.MinCompliance));
        const double alphaBend = static_cast<double>(std::max(child.BendCompliance, m_Params.MinCompliance));
        const double alphaTwist = static_cast<double>(std::max(child.TwistCompliance, m_Params.MinCompliance));

        // Effective stiffness K = dt^2 / alpha for potential energy 0.5 * c^T * (dt^2/alpha) * c.
        const Vec6 diagK{
            dtSq / alphaStretch,
            dtSq / alphaStretch,
            dtSq / alphaStretch,
            dtSq / alphaBend,
            dtSq / alphaTwist,
            dtSq / alphaBend};

        const Mathematics::Vector3 aP = parent.Orientation.Rotate(child.ParentAnchor);
        const Mathematics::Vector3 aC = child.Orientation.Rotate(child.ChildAnchor);
        const Mathematics::Vector3 cPos = (parent.Position + aP) - (child.Position + aC);

        const Mathematics::Quaternion targetQ = (parent.Orientation * child.RestRelativeOrientation).Normalized();
        glm::quat errQ = glm::normalize(glm::conjugate(targetQ.GetGLM()) * child.Orientation.GetGLM());
        if (errQ.w < 0.0f)
        {
            errQ = -errQ;
        }
        const Mathematics::Vector3 cRot{2.0f * errQ.x, 2.0f * errQ.y, 2.0f * errQ.z};

        const Vec6 residual{
            static_cast<double>(cPos.x),
            static_cast<double>(cPos.y),
            static_cast<double>(cPos.z),
            static_cast<double>(cRot.x),
            static_cast<double>(cRot.y),
            static_cast<double>(cRot.z)};

        // Jacobians J_p and J_c (6x6).
        Mat6 jP = ZeroMat6();
        Mat6 jC = ZeroMat6();

        const Mat3 skewAP = Skew3(aP);
        const Mat3 skewAC = Skew3(aC);
        for (int r = 0; r < 3; ++r)
        {
            At6(jP, r, r) = 1.0;
            At6(jC, r, r) = -1.0;
            for (int col = 0; col < 3; ++col)
            {
                At6(jP, r, col + 3) = -At3(skewAP, r, col);
                At6(jC, r, col + 3) = At3(skewAC, r, col);
            }
        }

        // Exact derivative of 2*vec(q_target^-1 * q_child) w.r.t. world rotation deltas.
        const Mat3 rotTargetT = Transpose3(QuatToMat3(targetQ));
        const Mat3 skewErr = Skew3(Mathematics::Vector3{errQ.x, errQ.y, errQ.z});
        Mat3 gMat{};
        for (int r = 0; r < 3; ++r)
        {
            for (int col = 0; col < 3; ++col)
            {
                const double eye = (r == col) ? static_cast<double>(errQ.w) : 0.0;
                At3(gMat, r, col) = eye - At3(skewErr, r, col);
            }
        }
        const Mat3 jRotC = Mul3(gMat, rotTargetT);

        for (int r = 0; r < 3; ++r)
        {
            for (int col = 0; col < 3; ++col)
            {
                At6(jP, r + 3, col + 3) = -At3(jRotC, r, col);
                At6(jC, r + 3, col + 3) = At3(jRotC, r, col);
            }
        }

        AddWeightedJtJ(outSystem.DiagBlocks[p], jP, diagK, jP);
        AddWeightedJtJ(outSystem.DiagBlocks[c], jC, diagK, jC);
        AddWeightedJtJ(outSystem.ParentChildBlocks[c], jP, diagK, jC);

        // RHS is -gradient: subtract J^T K c.
        Vec6 negRes{};
        for (std::size_t k = 0; k < 6; ++k)
        {
            negRes[k] = -residual[k];
        }
        AddWeightedJtVec(outSystem.Rhs[p], jP, diagK, negRes);
        AddWeightedJtVec(outSystem.Rhs[c], jC, diagK, negRes);
    }

    return true;
}

bool StiffRodSolver::SolveBlockTreeElimination(const RodLinearSystem& system,
                                               std::vector<std::array<double, 6>>& outDelta)
{
    const std::size_t n = system.DiagBlocks.size();
    outDelta.assign(n, ZeroVec6());
    if (n == 0 || system.TopoOrder.size() != n)
    {
        return n == 0;
    }

    std::vector<Mat6> elimA = system.DiagBlocks;
    std::vector<Vec6> elimG = system.Rhs;
    std::vector<Mat6> gain(n, ZeroMat6());
    std::vector<Vec6> partialZ(n, ZeroVec6());

    // Pass 1: Leaf-to-root 6x6 block Schur elimination.
    for (auto it = system.TopoOrder.rbegin(); it != system.TopoOrder.rend(); ++it)
    {
        const std::size_t node = static_cast<std::size_t>(*it);
        if (system.Fixed[node])
        {
            partialZ[node] = ZeroVec6();
            gain[node] = ZeroMat6();
            continue;
        }

        Mat6 invA{};
        if (!Invert6(elimA[node], invA))
        {
            return false;
        }

        partialZ[node] = Mul6Vec(invA, elimG[node]);

        const int parentIdx = system.Parents[node];
        if (parentIdx < 0)
        {
            continue;
        }
        const std::size_t parent = static_cast<std::size_t>(parentIdx);
        const Mat6& bPC = system.ParentChildBlocks[node];
        const Mat6 bCP = Transpose6(bPC);

        // Gain G_c = A_c^-1 * B_cp so delta_c = z_c - G_c * delta_p.
        gain[node] = Mul6(invA, bCP);

        if (!system.Fixed[parent])
        {
            // Schur update parent diagonal and RHS: A_p -= B_pc * G_c, g_p -= B_pc * z_c.
            const Mat6 schur = Mul6(bPC, gain[node]);
            for (std::size_t k = 0; k < 36; ++k)
            {
                elimA[parent][k] -= schur[k];
            }
            const Vec6 rhsUpdate = Mul6Vec(bPC, partialZ[node]);
            for (std::size_t k = 0; k < 6; ++k)
            {
                elimG[parent][k] -= rhsUpdate[k];
            }
        }
    }

    // Pass 2: Root-to-leaf back-substitution.
    for (int nodeInt : system.TopoOrder)
    {
        const std::size_t node = static_cast<std::size_t>(nodeInt);
        if (system.Fixed[node])
        {
            outDelta[node] = ZeroVec6();
            continue;
        }
        const int parentIdx = system.Parents[node];
        if (parentIdx < 0 || system.Fixed[static_cast<std::size_t>(parentIdx)])
        {
            outDelta[node] = partialZ[node];
        }
        else
        {
            const Vec6 coupled = Mul6Vec(gain[node], outDelta[static_cast<std::size_t>(parentIdx)]);
            for (std::size_t k = 0; k < 6; ++k)
            {
                outDelta[node][k] = partialZ[node][k] - coupled[k];
            }
        }
    }

    return true;
}

bool StiffRodSolver::SolveBlockTreeDenseReference(const RodLinearSystem& system,
                                                  std::vector<std::array<double, 6>>& outDelta)
{
    const std::size_t n = system.DiagBlocks.size();
    outDelta.assign(n, ZeroVec6());
    if (n == 0)
    {
        return true;
    }

    const std::size_t dim = n * 6u;
    std::vector<double> mat(dim * dim, 0.0);
    std::vector<double> rhs(dim, 0.0);

    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t base = i * 6u;
        if (system.Fixed[i])
        {
            for (std::size_t r = 0; r < 6; ++r)
            {
                mat[(base + r) * dim + (base + r)] = 1.0;
                rhs[base + r] = 0.0;
            }
            continue;
        }

        for (int r = 0; r < 6; ++r)
        {
            rhs[base + static_cast<std::size_t>(r)] = system.Rhs[i][static_cast<std::size_t>(r)];
            for (int c = 0; c < 6; ++c)
            {
                mat[(base + static_cast<std::size_t>(r)) * dim + (base + static_cast<std::size_t>(c))] =
                    At6(system.DiagBlocks[i], r, c);
            }
        }

        const int pIdx = system.Parents[i];
        if (pIdx >= 0 && !system.Fixed[static_cast<std::size_t>(pIdx)])
        {
            const std::size_t pBase = static_cast<std::size_t>(pIdx) * 6u;
            const Mat6& bPC = system.ParentChildBlocks[i];
            for (int r = 0; r < 6; ++r)
            {
                for (int c = 0; c < 6; ++c)
                {
                    const double v = At6(bPC, r, c);
                    mat[(pBase + static_cast<std::size_t>(r)) * dim + (base + static_cast<std::size_t>(c))] = v;
                    mat[(base + static_cast<std::size_t>(c)) * dim + (pBase + static_cast<std::size_t>(r))] = v;
                }
            }
        }
    }

    // Gaussian elimination with partial pivoting.
    for (std::size_t col = 0; col < dim; ++col)
    {
        std::size_t pivotRow = col;
        double maxAbs = std::abs(mat[col * dim + col]);
        for (std::size_t r = col + 1; r < dim; ++r)
        {
            const double val = std::abs(mat[r * dim + col]);
            if (val > maxAbs)
            {
                maxAbs = val;
                pivotRow = r;
            }
        }
        if (maxAbs < kPivotEps)
        {
            return false;
        }
        if (pivotRow != col)
        {
            for (std::size_t c = col; c < dim; ++c)
            {
                std::swap(mat[col * dim + c], mat[pivotRow * dim + c]);
            }
            std::swap(rhs[col], rhs[pivotRow]);
        }
        const double pivot = mat[col * dim + col];
        for (std::size_t r = col + 1; r < dim; ++r)
        {
            const double factor = mat[r * dim + col] / pivot;
            if (factor == 0.0) continue;
            for (std::size_t c = col; c < dim; ++c)
            {
                mat[r * dim + c] -= factor * mat[col * dim + c];
            }
            rhs[r] -= factor * rhs[col];
        }
    }

    std::vector<double> sol(dim, 0.0);
    for (std::size_t ri = dim; ri > 0; --ri)
    {
        const std::size_t r = ri - 1u;
        double sum = rhs[r];
        for (std::size_t c = r + 1; c < dim; ++c)
        {
            sum -= mat[r * dim + c] * sol[c];
        }
        sol[r] = sum / mat[r * dim + r];
    }

    for (std::size_t i = 0; i < n; ++i)
    {
        for (std::size_t k = 0; k < 6; ++k)
        {
            outDelta[i][k] = sol[i * 6u + k];
        }
    }
    return true;
}

void StiffRodSolver::Step(float dt)
{
    if (!m_TopologyValid || dt <= 0.0f || m_Segments.empty())
    {
        return;
    }

    const float linDamp = std::clamp(1.0f - m_Params.LinearDamping, 0.0f, 1.0f);
    const float angDamp = std::clamp(1.0f - m_Params.AngularDamping, 0.0f, 1.0f);

    // 1. Save previous state and compute unconstrained inertial prediction.
    for (RodSegment& seg : m_Segments)
    {
        seg.PrevPosition = seg.Position;
        seg.PrevOrientation = seg.Orientation;

        if (seg.Kinematic)
        {
            seg.PredictedPosition = seg.Position;
            seg.PredictedOrientation = seg.Orientation;
            continue;
        }

        const Mathematics::Vector3 linAccel = m_Params.Gravity + seg.ExternalForce * (1.0f / seg.Mass);
        seg.LinearVelocity = (seg.LinearVelocity + linAccel * dt) * linDamp;
        seg.PredictedPosition = seg.Position + seg.LinearVelocity * dt;
        seg.Position = seg.PredictedPosition;

        const Mat3 rot = QuatToMat3(seg.Orientation);
        const Mat3 rotT = Transpose3(rot);
        Mat3 localInvI{};
        At3(localInvI, 0, 0) = 1.0 / static_cast<double>(seg.LocalInertia.x);
        At3(localInvI, 1, 1) = 1.0 / static_cast<double>(seg.LocalInertia.y);
        At3(localInvI, 2, 2) = 1.0 / static_cast<double>(seg.LocalInertia.z);
        const Mat3 worldInvI = Mul3(Mul3(rot, localInvI), rotT);

        Mathematics::Vector3 angAccel{
            static_cast<float>(At3(worldInvI, 0, 0) * seg.ExternalTorque.x +
                               At3(worldInvI, 0, 1) * seg.ExternalTorque.y +
                               At3(worldInvI, 0, 2) * seg.ExternalTorque.z),
            static_cast<float>(At3(worldInvI, 1, 0) * seg.ExternalTorque.x +
                               At3(worldInvI, 1, 1) * seg.ExternalTorque.y +
                               At3(worldInvI, 1, 2) * seg.ExternalTorque.z),
            static_cast<float>(At3(worldInvI, 2, 0) * seg.ExternalTorque.x +
                               At3(worldInvI, 2, 1) * seg.ExternalTorque.y +
                               At3(worldInvI, 2, 2) * seg.ExternalTorque.z)};
        seg.AngularVelocity = (seg.AngularVelocity + angAccel * dt) * angDamp;
        seg.PredictedOrientation = ApplyRotationDelta(seg.Orientation, seg.AngularVelocity * dt);
        seg.Orientation = seg.PredictedOrientation;
    }

    // 2. Direct Gauss-Newton iterations with O(N) leaf-to-root block elimination.
    RodLinearSystem system;
    std::vector<Vec6> delta;
    m_LastNewtonIterations = 0;

    for (int iter = 0; iter < m_Params.NewtonIterations; ++iter)
    {
        if (!AssembleNewtonSystem(dt, system))
        {
            break;
        }
        if (!SolveBlockTreeElimination(system, delta))
        {
            break;
        }

        double maxStepNorm = 0.0;
        for (std::size_t i = 0; i < m_Segments.size(); ++i)
        {
            RodSegment& seg = m_Segments[i];
            if (seg.Kinematic)
            {
                continue;
            }
            const Mathematics::Vector3 dp = ClampVecLen(
                Mathematics::Vector3{
                    static_cast<float>(delta[i][0]),
                    static_cast<float>(delta[i][1]),
                    static_cast<float>(delta[i][2])},
                m_Params.MaxLinearStep);
            const Mathematics::Vector3 dTheta = ClampVecLen(
                Mathematics::Vector3{
                    static_cast<float>(delta[i][3]),
                    static_cast<float>(delta[i][4]),
                    static_cast<float>(delta[i][5])},
                m_Params.MaxAngularStep);

            seg.Position = seg.Position + dp;
            seg.Orientation = ApplyRotationDelta(seg.Orientation, dTheta);

            const double stepNorm = static_cast<double>(dp.Length() + dTheta.Length());
            maxStepNorm = std::max(maxStepNorm, stepNorm);
        }

        ++m_LastNewtonIterations;
        if (maxStepNorm < 1.0e-5)
        {
            break;
        }
    }

    // 3. Recover implicit velocities from corrected state.
    const float invDt = 1.0f / dt;
    for (RodSegment& seg : m_Segments)
    {
        if (seg.Kinematic)
        {
            seg.LinearVelocity = Mathematics::Vector3{};
            seg.AngularVelocity = Mathematics::Vector3{};
            continue;
        }
        seg.LinearVelocity = (seg.Position - seg.PrevPosition) * invDt;
        const Mathematics::Quaternion qDiff = (seg.Orientation * seg.PrevOrientation.Conjugated()).Normalized();
        seg.AngularVelocity = LogQuaternion(qDiff) * invDt;
    }
}

RodDiagnostics StiffRodSolver::ComputeDiagnostics() const
{
    RodDiagnostics diag;
    diag.SegmentCount = m_Segments.size();
    diag.TopologyValid = m_TopologyValid;
    diag.LastNewtonIterations = m_LastNewtonIterations;

    double potentialSum = 0.0;
    for (const RodSegment& child : m_Segments)
    {
        if (child.ParentIndex < 0 || static_cast<std::size_t>(child.ParentIndex) >= m_Segments.size())
        {
            continue;
        }
        const RodSegment& parent = m_Segments[static_cast<std::size_t>(child.ParentIndex)];
        const Mathematics::Vector3 aP = parent.Orientation.Rotate(child.ParentAnchor);
        const Mathematics::Vector3 aC = child.Orientation.Rotate(child.ChildAnchor);
        const float stretchErr = ((parent.Position + aP) - (child.Position + aC)).Length();
        const float rotErr = ComputeRotationError(parent.Orientation,
                                                  child.RestRelativeOrientation,
                                                  child.Orientation).Length();

        diag.MaxStretchError = std::max(diag.MaxStretchError, stretchErr);
        diag.MaxBendTwistError = std::max(diag.MaxBendTwistError, rotErr);
        potentialSum += static_cast<double>(stretchErr) + static_cast<double>(rotErr);
    }

    diag.TotalPotentialResidual = static_cast<float>(potentialSum);
    return diag;
}

} // namespace GameEngine::FluidPhysics
