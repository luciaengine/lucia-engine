import type { LuciaErrorCode } from '../lucia.js';

/** Every error the library throws or rejects with. The message states the fix. */
export class LuciaError extends Error {
    readonly code: LuciaErrorCode;

    constructor(code: LuciaErrorCode, message: string) {
        super(message);
        this.name = 'LuciaError';
        this.code = code;
    }
}
