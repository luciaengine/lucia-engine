// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GE_DRIFT_VEHICLE_ABI_VERSION 1u
#define GE_DRIFT_VEHICLE_WHEEL_COUNT 4u
#define GE_DRIFT_VEHICLE_GEAR_COUNT 6u

// Flat C-ABI surface values mirror GameEngine::Physics::SurfaceKind (0..10).
// Vector fields are exposed as scalar x/y/z components to keep the ABI layout
// explicit and portable across C#, native plugins, and WASM hosts.

typedef struct GeDriftVehicleConfig
{
    float wheelbase;
    float wheelRadius;
    float frontTrack;
    float rearTrack;
    float massKg;
    uint32_t drivetrainMode; // 0 = AWD, 1 = RWD, 2 = FWD
    float rearTorqueBiasGrip;
    float rearTorqueBiasSlide;
    float powerScale;
    float gripScale;
    float finalDriveRatio;
    float idleRpm;
    float redlineRpm;
    float upshiftRpmLow;
    float upshiftRpmHigh;
    float downshiftRpmBase;
    float downshiftRpmMaxAllowed;
    float upshiftTimeSeconds;
    float downshiftTimeSeconds;
    float reverseGearRatio;
    float forwardGearRatios[GE_DRIFT_VEHICLE_GEAR_COUNT];
    float suspensionStiffness;
    float suspensionDamping;
    float rollStiffness;
    float rollDamping;
    float pitchStiffness;
    float pitchDamping;
    float maxSteerRadians;
    float nitroDurationSeconds;
    float nitroCooldownSeconds;
    float nitroAccelMps2;
    float gravity;
} GeDriftVehicleConfig;

typedef struct GeDriftVehicleInput
{
    float steer;
    float throttle;
    float brake;
    uint8_t handbrake;
    uint8_t nitro;
    uint8_t reserved0;
    uint8_t reserved1;
} GeDriftVehicleInput;

typedef struct GeDriftSurfaceSample
{
    double height;
    float normalX;
    float normalY;
    float normalZ;
    uint8_t surfaceKind;
    uint8_t grounded;
    uint8_t reserved0;
    uint8_t reserved1;
    float puddleDepth;
    float rutSlope;
    float compaction;
} GeDriftSurfaceSample;

typedef struct GeDriftWheelContact
{
    double worldPosX;
    double worldPosY;
    double worldPosZ;
    double prevWorldPosX;
    double prevWorldPosY;
    double prevWorldPosZ;
    uint8_t grounded;
    uint8_t surfaceKind;
    uint8_t carryOverSurface;
    uint8_t reserved0;
    float slipRatio;
    float slipAngle;
    float normalLoad;
    float speedMps;
    float puddleDepth;
    float compaction;
    float rutSlope;
    float carryOverAmount;
    float suspensionHeight;
    float spinAngle;
    float steerAngle;
} GeDriftWheelContact;

typedef struct GeDriftChaseCamera
{
    float cameraYaw;
    float cameraYawRate;
    float cameraSpeed;
    float cameraGrade;
    float cameraSurge;
    float cameraLean;
    float behindDistance;
    float heightOffset;
    float fovBoostDegrees;
    float lookOffset;
    float bankAngle;
    double cameraPosX;
    double cameraPosY;
    double cameraPosZ;
    double lookTargetX;
    double lookTargetY;
    double lookTargetZ;
} GeDriftChaseCamera;

typedef struct GeDriftAfterfire
{
    float ageSeconds;
    float strength;
    float intensity;
    uint8_t active;
    uint8_t nitroActive;
    uint8_t reserved0;
    uint8_t reserved1;
    float nitroRemainingSeconds;
    float nitroCooldownRemainingSeconds;
} GeDriftAfterfire;

typedef struct GeDriftVehicleState
{
    uint32_t abiVersion;
    uint32_t reserved0;
    uint64_t tickCount;
    double posX;
    double posY;
    double posZ;
    float yaw;
    float grade;
    float forwardSpeed;
    float sidewaysSpeed;
    float yawRate;
    float steering;
    float wheelAngle;
    float frontSlip;
    float rearSlip;
    float bodySlipAngle;
    int32_t gear;
    float rpm;
    float shiftTime;
    float boost;
    float gas;
    float lift;
    float lock;
    float skid;
    float transfer;
    uint8_t braking;
    uint8_t reserved1;
    uint8_t reserved2;
    uint8_t reserved3;
    float rearTorqueSplit;
    float frontTorqueSplit;
    float impact;
    float rumbleLow;
    float rumbleHigh;
    float heave;
    float roll;
    float pitch;
    float verticalLoad;
    float articulation;
    GeDriftChaseCamera chaseCamera;
    GeDriftAfterfire afterfire;
} GeDriftVehicleState;

typedef struct GeDriftReplayVerification
{
    uint8_t matches;
    uint8_t reserved0;
    uint8_t reserved1;
    uint8_t reserved2;
    uint32_t reserved3;
    uint64_t verifiedTicks;
    uint64_t firstMismatchTick;
    uint64_t expectedDigest;
    uint64_t actualDigest;
} GeDriftReplayVerification;

typedef void (*GeDriftSurfaceSamplerFn)(double worldX,
                                        double worldY,
                                        double worldZ,
                                        GeDriftSurfaceSample* outSample,
                                        void* userData);

typedef struct GeDriftVehicleHandle GeDriftVehicleHandle;

uint32_t ge_drift_vehicle_abi_version(void);
void ge_drift_vehicle_default_config(uint32_t presetId, GeDriftVehicleConfig* outConfig);
GeDriftVehicleHandle* ge_drift_vehicle_create(const GeDriftVehicleConfig* config);
void ge_drift_vehicle_destroy(GeDriftVehicleHandle* handle);
void ge_drift_vehicle_reset(GeDriftVehicleHandle* handle,
                            double posX,
                            double posY,
                            double posZ,
                            float yawRadians,
                            GeDriftSurfaceSamplerFn sampler,
                            void* userData);
void ge_drift_vehicle_step_fixed(GeDriftVehicleHandle* handle,
                                 const GeDriftVehicleInput* input,
                                 GeDriftSurfaceSamplerFn sampler,
                                 void* userData);
uint32_t ge_drift_vehicle_advance(GeDriftVehicleHandle* handle,
                                  double deltaSeconds,
                                  const GeDriftVehicleInput* input,
                                  GeDriftSurfaceSamplerFn sampler,
                                  void* userData);
int ge_drift_vehicle_get_state(const GeDriftVehicleHandle* handle, GeDriftVehicleState* outState);
int ge_drift_vehicle_get_wheel_contact(const GeDriftVehicleHandle* handle,
                                       uint32_t wheelIndex,
                                       GeDriftWheelContact* outContact);
uint64_t ge_drift_vehicle_state_digest(const GeDriftVehicleHandle* handle);
int ge_drift_vehicle_verify_replay(const GeDriftVehicleConfig* config,
                                   double initialPosX,
                                   double initialPosY,
                                   double initialPosZ,
                                   float initialYaw,
                                   const GeDriftVehicleInput* inputs,
                                   uint32_t inputCount,
                                   uint64_t expectedFinalDigest,
                                   GeDriftSurfaceSamplerFn sampler,
                                   void* userData,
                                   GeDriftReplayVerification* outResult);

#ifdef __cplusplus
} // extern "C"
#endif
