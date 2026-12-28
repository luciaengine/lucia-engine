// The implementation's exports have the types lucia.d.ts declares.
import type * as Api from '../../lucia.js';
import * as Impl from '../../src/index.js';

export const conformance: {
    Engine: typeof Api.Engine;
    OrbitControls: typeof Api.OrbitControls;
    LuciaError: typeof Api.LuciaError;
    Vector3: typeof Api.Vector3;
    Transform: typeof Api.Transform;
    Light: typeof Api.Light;
    LocalBounds: typeof Api.LocalBounds;
    MeshRenderer: typeof Api.MeshRenderer;
    Camera: typeof Api.Camera;
    SkyEnvironment: typeof Api.SkyEnvironment;
    LuciaRenderer: typeof Api.LuciaRenderer;
    CompatAuditor: typeof Api.CompatAuditor;
    ClusterLodStream: typeof Api.ClusterLodStream;
} = Impl;
