'use strict';

const fs = require('fs');
const path = require('path');
const gpuControl = require('../src/main/gpuControl');

describe('normalizeControl', () => {
  it('accepts per-card values and null driver defaults', () => {
    expect(gpuControl.normalizeControl({
      powerLimitW: 220,
      fanPercent: 70,
      coreClockMhz: 2200,
      memClockMhz: 7001,
    })).toEqual({
      ok: true,
      control: { powerLimitW: 220, fanPercent: 70, coreClockMhz: 2200, memClockMhz: 7001 },
    });
    expect(gpuControl.normalizeControl({
      powerLimitW: null,
      fanPercent: null,
      coreClockMhz: null,
      memClockMhz: null,
    }).ok).toBe(true);
  });

  it.each([
    ['powerLimitW', 0],
    ['fanPercent', 101],
    ['coreClockMhz', 1.5],
    ['memClockMhz', '7001'],
  ])('rejects an invalid %s', (key, value) => {
    const input = { powerLimitW: null, fanPercent: null, coreClockMhz: null, memClockMhz: null };
    input[key] = value;
    expect(gpuControl.normalizeControl(input).ok).toBe(false);
  });
});

describe('applyControl', () => {
  function addon(overrides = {}) {
    return Object.assign({
      setPowerLimit: jest.fn(() => ({ ok: true })),
      resetPowerLimit: jest.fn(() => ({ ok: true })),
      setFanSpeed: jest.fn(() => ({ ok: true })),
      resetFanSpeed: jest.fn(() => ({ ok: true })),
      setCoreClock: jest.fn(() => ({ ok: true })),
      resetCoreClock: jest.fn(() => ({ ok: true })),
      setMemoryClock: jest.fn(() => ({ ok: true })),
      resetMemoryClock: jest.fn(() => ({ ok: true })),
    }, overrides);
  }

  it('applies explicit values to the requested card', () => {
    const a = addon();
    const result = gpuControl.applyControl(a, 1, {
      powerLimitW: 220,
      fanPercent: 70,
      coreClockMhz: 2200,
      memClockMhz: 7001,
    });
    expect(result).toEqual({ ok: true, errors: [] });
    expect(a.setPowerLimit).toHaveBeenCalledWith(1, 220);
    expect(a.setFanSpeed).toHaveBeenCalledWith(1, 70);
    expect(a.setCoreClock).toHaveBeenCalledWith(1, 2200);
    expect(a.setMemoryClock).toHaveBeenCalledWith(1, 7001);
  });

  it('uses the driver defaults for null values', () => {
    const a = addon();
    gpuControl.applyControl(a, 0, {
      powerLimitW: null,
      fanPercent: null,
      coreClockMhz: null,
      memClockMhz: null,
    });
    expect(a.resetPowerLimit).toHaveBeenCalledWith(0);
    expect(a.resetFanSpeed).toHaveBeenCalledWith(0);
    expect(a.resetCoreClock).toHaveBeenCalledWith(0);
    expect(a.resetMemoryClock).toHaveBeenCalledWith(0);
  });

  it('continues after one unsupported control and reports only that failure', () => {
    const a = addon({ setFanSpeed: jest.fn(() => ({ ok: false, error: 'Not Supported' })) });
    const result = gpuControl.applyControl(a, 0, {
      powerLimitW: 220,
      fanPercent: 70,
      coreClockMhz: 2200,
      memClockMhz: 7001,
    });
    expect(result.ok).toBe(false);
    expect(result.errors).toEqual(['fan speed: Not Supported']);
    expect(a.setPowerLimit).toHaveBeenCalled();
    expect(a.setCoreClock).toHaveBeenCalled();
    expect(a.setMemoryClock).toHaveBeenCalled();
  });
});

describe('applySaved', () => {
  it('applies only valid numeric card entries', () => {
    const a = {
      resetPowerLimit: jest.fn(() => ({ ok: true })),
      resetFanSpeed: jest.fn(() => ({ ok: true })),
      resetCoreClock: jest.fn(() => ({ ok: true })),
      resetMemoryClock: jest.fn(() => ({ ok: true })),
    };
    const control = { powerLimitW: null, fanPercent: null, coreClockMhz: null, memClockMhz: null };
    const results = gpuControl.applySaved(a, { 0: control, bad: control, 2000: control });
    expect(results).toHaveLength(1);
    expect(results[0].index).toBe(0);
    expect(a.resetPowerLimit).toHaveBeenCalledTimes(1);
  });

  it('ignores non-object settings and invalid control objects', () => {
    expect(gpuControl.applySaved(null, null)).toEqual([]);
    expect(gpuControl.applySaved(null, [])).toEqual([]);
    expect(gpuControl.applySaved(null, { 0: { powerLimitW: 0 } })).toEqual([]);
  });
});

describe('candidates and loadAddon', () => {
  afterEach(() => jest.restoreAllMocks());

  it('lists the packaged, vendor and build-tree locations', () => {
    expect(gpuControl.candidates({ resourcesPath: '/res', earnDir: '/earn' })).toEqual([
      path.join('/res', 'native', 'mvss-gpu-control.node'),
      path.join('/earn', 'vendor', 'native', 'mvss-gpu-control.node'),
      path.join('/earn', 'native', 'control', 'build', 'gpu_control.node'),
    ]);
    expect(gpuControl.candidates({ resourcesPath: null, earnDir: '/earn' })).toEqual([
      path.join('/earn', 'vendor', 'native', 'mvss-gpu-control.node'),
      path.join('/earn', 'native', 'control', 'build', 'gpu_control.node'),
    ]);
    expect(gpuControl.candidates().length).toBeGreaterThan(1);
  });

  it('returns an injected addon as-is, including null', () => {
    const addon = { list: jest.fn() };
    expect(gpuControl.loadAddon({ addon })).toBe(addon);
    expect(gpuControl.loadAddon({ addon: null })).toBeNull();
  });

  it('answers null when no candidate exists', () => {
    expect(gpuControl.loadAddon({ resourcesPath: '/none-res', earnDir: '/none-earn' })).toBeNull();
    // The no-options shape is what production uses; whether a built addon is
    // present depends on the machine running the test.
    const diskAddon = gpuControl.loadAddon();
    expect(diskAddon === null || typeof diskAddon === 'object').toBe(true);
  });

  it('loads the first existing candidate through the injected loader', () => {
    const expected = path.join('/res', 'native', 'mvss-gpu-control.node');
    jest.spyOn(fs, 'existsSync').mockImplementation((file) => file === expected);
    const addon = { list: jest.fn() };
    const requireFn = jest.fn(() => addon);
    expect(gpuControl.loadAddon({ resourcesPath: '/res', earnDir: '/earn', requireFn })).toBe(addon);
    expect(requireFn).toHaveBeenCalledWith(expected);
  });

  it('answers null when the addon cannot be loaded', () => {
    jest.spyOn(fs, 'existsSync').mockReturnValue(true);
    const requireFn = jest.fn(() => { throw new Error('bad addon'); });
    expect(gpuControl.loadAddon({ resourcesPath: '/res', earnDir: '/earn', requireFn })).toBeNull();
    // Without an injected loader the real require is tried and its failure is caught too.
    expect(gpuControl.loadAddon({ resourcesPath: '/missing', earnDir: '/missing' })).toBeNull();
  });
});

describe('more validation and failure paths', () => {
  it('rejects missing and array input because every control value is absent', () => {
    expect(gpuControl.normalizeControl(null).ok).toBe(false);
    expect(gpuControl.normalizeControl([]).ok).toBe(false);
  });

  it('rejects values above the accepted range', () => {
    expect(gpuControl.normalizeControl({
      powerLimitW: 2001,
      fanPercent: null,
      coreClockMhz: null,
      memClockMhz: null,
    }).ok).toBe(false);
  });

  it('reports a missing addon, missing methods, throws and driver failures', () => {
    expect(gpuControl.applyControl(null, 0, {
      powerLimitW: null, fanPercent: null, coreClockMhz: null, memClockMhz: null,
    })).toEqual({ ok: false, errors: ['the NVIDIA control addon is not available'] });

    const missing = {};
    const control = { powerLimitW: 220, fanPercent: 70, coreClockMhz: 2200, memClockMhz: 7001 };
    const missingResult = gpuControl.applyControl(missing, 0, control);
    expect(missingResult.ok).toBe(false);
    expect(missingResult.errors).toHaveLength(4);
    expect(missingResult.errors[0]).toBe('power limit: the NVIDIA control addon does not expose this setting');

    const throwing = {
      setPowerLimit: jest.fn(() => { throw new Error('thrown'); }),
      setFanSpeed: jest.fn(() => null),
      setCoreClock: jest.fn(() => ({ ok: false })),
      setMemoryClock: jest.fn(() => ({ ok: false, error: 42 })),
    };
    const result = gpuControl.applyControl(throwing, 0, control);
    expect(result.errors).toEqual([
      'power limit: thrown',
      'fan speed: the driver refused the setting',
      'core clock: the driver refused the setting',
      'memory clock: 42',
    ]);
  });
});

describe('list', () => {
  it('supports the production no-options call', () => {
    const answer = gpuControl.list();
    expect(typeof answer.ok).toBe('boolean');
    expect(Array.isArray(answer.cards)).toBe(true);
  });

  it('answers unavailable without an addon or list method', () => {
    expect(gpuControl.list({ addon: null })).toEqual({
      ok: false,
      error: 'the NVIDIA control addon is not available',
      cards: [],
    });
    expect(gpuControl.list({ addon: {} }).error).toBe('the NVIDIA control addon is not available');
  });

  it('returns the addon answer with defaults for missing fields', () => {
    expect(gpuControl.list({ addon: { list: () => ({ cards: [{ index: 0 }] }) } })).toEqual({
      ok: false,
      cards: [{ index: 0 }],
    });
  });

  it('handles a null answer and a throwing addon', () => {
    expect(gpuControl.list({ addon: { list: () => null } })).toEqual({
      ok: false,
      error: 'the NVIDIA control addon gave no answer',
      cards: [],
    });
    expect(gpuControl.list({ addon: { list: () => { throw new Error('broken'); } } })).toEqual({
      ok: false,
      error: 'broken',
      cards: [],
    });
  });
});

describe('validIndex', () => {
  it('accepts only small whole-number card indices', () => {
    expect(gpuControl.validIndex(0)).toBe(true);
    expect(gpuControl.validIndex(1024)).toBe(true);
    expect(gpuControl.validIndex(-1)).toBe(false);
    expect(gpuControl.validIndex(1025)).toBe(false);
    expect(gpuControl.validIndex(1.5)).toBe(false);
  });
});
