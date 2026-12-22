// Adaptive quality tiers and frame-time step-down controller for the web player.
// Adapted in structure from RaySynapse (MIT, georgevibing/raysynapse commit d1572622bc64f60a27dc20725aca8b873c279552).

export type QualityTier = 'auto' | 'low' | 'medium' | 'high';
export type ResolvedQualityTier = 'low' | 'medium' | 'high';

export interface QualityPreset {
    readonly tier: ResolvedQualityTier;
    readonly maxDpr: number;
    readonly maxPixels: number;
    readonly renderScale: number;
}

export const kQualityPresets: Readonly<Record<ResolvedQualityTier, QualityPreset>> = Object.freeze({
    high: Object.freeze({ tier: 'high', maxDpr: 2, maxPixels: 2560 * 1440, renderScale: 1.0 }),
    medium: Object.freeze({ tier: 'medium', maxDpr: 1.5, maxPixels: 1920 * 1080, renderScale: 0.85 }),
    low: Object.freeze({ tier: 'low', maxDpr: 1, maxPixels: 1280 * 720, renderScale: 0.67 }),
});

const kWindowSize = 30;
const kCooldownFrames = 60;
const kStepDownP90Ms = 22;
const kOutlierFrameMs = 250;

export class QualityTierController {
    private m_Mode: QualityTier;
    private m_Active: ResolvedQualityTier;
    private readonly m_Samples: number[] = [];
    private m_Cooldown = 0;

    constructor(mode: QualityTier, options: { isMobile: boolean; softwareAdapter?: boolean }) {
        this.m_Mode = mode;
        this.m_Active = QualityTierController.resolveInitial(mode, options);
    }

    static resolveInitial(mode: QualityTier, options: { isMobile: boolean; softwareAdapter?: boolean }): ResolvedQualityTier {
        if (mode !== 'auto') return mode;
        if (options.isMobile) return 'low';
        if (options.softwareAdapter) return 'medium';
        return 'high';
    }

    get mode(): QualityTier {
        return this.m_Mode;
    }

    get active(): ResolvedQualityTier {
        return this.m_Active;
    }

    get preset(): QualityPreset {
        return kQualityPresets[this.m_Active];
    }

    setTier(tier: QualityTier, options: { isMobile: boolean; softwareAdapter?: boolean }): ResolvedQualityTier {
        this.m_Mode = tier;
        this.m_Active = QualityTierController.resolveInitial(tier, options);
        this.m_Samples.length = 0;
        this.m_Cooldown = 0;
        return this.m_Active;
    }

    recordFrameMs(frameMs: number): ResolvedQualityTier | null {
        if (this.m_Mode !== 'auto' || this.m_Active === 'low') return null;
        if (!Number.isFinite(frameMs) || frameMs <= 0 || frameMs > kOutlierFrameMs) return null;

        if (this.m_Cooldown > 0) {
            --this.m_Cooldown;
            return null;
        }

        this.m_Samples.push(frameMs);
        if (this.m_Samples.length < kWindowSize) return null;

        const sorted = [...this.m_Samples].sort((a, b) => a - b);
        const p90Index = Math.min(sorted.length - 1, Math.floor(sorted.length * 0.9));
        const p90 = sorted[p90Index];
        this.m_Samples.length = 0;

        if (p90 <= kStepDownP90Ms) return null;
        this.m_Active = this.m_Active === 'high' ? 'medium' : 'low';
        this.m_Cooldown = kCooldownFrames;
        return this.m_Active;
    }
}
