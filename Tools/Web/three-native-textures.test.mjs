import assert from 'node:assert/strict';
import test from 'node:test';
import { verifySurfaceTextures } from './three-native-textures.mjs';

const shader = '// @texture albedoMap srgb\n// @texture normalMap linear\n// @texture detailAlbedoMap srgb';
const expected = {
    albedoMap: 'rock.jpg',
    normalMap: 'rock_N.png',
    detailAlbedoMap: 'soil.jpg',
};
const textures = Object.fromEntries(Object.entries(expected).map(([name, path]) => [name, { path }]));
const material = { materialName: 'Bank', textures };
const exists = path => Object.values(expected).includes(path);

test('a native conversion keeps both slope scans and the normal, even on a shared terrain tag', () => {
    verifySurfaceTextures(material, shader, expected, exists);
    const soilOnly = { ...material, textures: { albedoMap: textures.detailAlbedoMap } };
    assert.throws(() => verifySurfaceTextures(soilOnly, shader, expected, exists), /Bank.*albedoMap.*rock.jpg/);
    const unlit = '// @texture albedoMap srgb';
    assert.throws(() => verifySurfaceTextures(material, unlit, expected, exists), /Bank.*normalMap/);
});

test('missing files and color decoding on packed data stop the bake', () => {
    const wrong = shader.replace('normalMap linear', 'normalMap srgb');
    assert.throws(() => verifySurfaceTextures(material, wrong, expected, exists), /normalMap.*linear/);
    assert.throws(() => verifySurfaceTextures(material, shader, expected, path => path !== 'soil.jpg'), /soil.jpg/);
});
