'use strict';

// Per-card NVIDIA control behind Settings → GPU Control. The hardware calls
// live in native/control/gpu_control.cc; this file validates what the renderer
// sends, applies each control independently, and keeps one control failure
// (fan control unsupported on many GeForce cards, for one) from blocking the
// others.

const fs = require('fs');
const path = require('path');

const FILE = 'mvss-gpu-control.node';

function candidates({ resourcesPath = process.resourcesPath, earnDir = path.join(__dirname, '..', '..') } = {}) {
  return [
    resourcesPath ? path.join(resourcesPath, 'native', FILE) : null,
    path.join(earnDir, 'vendor', 'native', FILE),
    path.join(earnDir, 'native', 'control', 'build', 'gpu_control.node'),
  ].filter(Boolean);
}

function loadAddon(opts = {}) {
  if (Object.prototype.hasOwnProperty.call(opts, 'addon')) return opts.addon;
  const files = candidates(opts);
  const file = files.find((p) => fs.existsSync(p));
  if (!file) return null;
  const requireFn = opts.requireFn || require;
  try {
    return requireFn(file);
  } catch (e) {
    return null;
  }
}

function integerOrNull(value, lo, hi) {
  if (value === null) return null;
  if (!Number.isInteger(value) || value < lo || value > hi) return undefined;
  return value;
}

// null means the driver default: default power limit, automatic fan, unlocked
// clocks. undefined means the input was invalid rather than automatic.
function normalizeControl(input) {
  const src = input && typeof input === 'object' && !Array.isArray(input) ? input : {};
  const control = {
    powerLimitW: integerOrNull(src.powerLimitW, 1, 2000),
    fanPercent: integerOrNull(src.fanPercent, 0, 100),
    coreClockMhz: integerOrNull(src.coreClockMhz, 1, 6000),
    memClockMhz: integerOrNull(src.memClockMhz, 1, 24000),
  };
  const invalid = Object.keys(control).filter((key) => control[key] === undefined);
  if (invalid.length) return { ok: false, error: 'invalid GPU control value: ' + invalid.join(', ') };
  return { ok: true, control };
}

function resultError(result) {
  return !result || result.ok === false ? String((result && result.error) || 'the driver refused the setting') : null;
}

// Apply the four controls independently. A card that refuses fan control can
// still take its power and clock settings, and the answer names every failure.
function applyControl(addon, index, control) {
  if (!addon) return { ok: false, errors: ['the NVIDIA control addon is not available'] };
  const calls = [
    ['power limit', control.powerLimitW === null ? 'resetPowerLimit' : 'setPowerLimit', control.powerLimitW],
    ['fan speed', control.fanPercent === null ? 'resetFanSpeed' : 'setFanSpeed', control.fanPercent],
    ['core clock', control.coreClockMhz === null ? 'resetCoreClock' : 'setCoreClock', control.coreClockMhz],
    ['memory clock', control.memClockMhz === null ? 'resetMemoryClock' : 'setMemoryClock', control.memClockMhz],
  ];
  const errors = [];
  for (const [label, method, value] of calls) {
    if (typeof addon[method] !== 'function') {
      errors.push(label + ': the NVIDIA control addon does not expose this setting');
      continue;
    }
    let result;
    try {
      result = value === null ? addon[method](index) : addon[method](index, value);
    } catch (e) {
      result = { ok: false, error: e.message };
    }
    const error = resultError(result);
    if (error) errors.push(label + ': ' + error);
  }
  return { ok: errors.length === 0, errors };
}

function validIndex(index) {
  return Number.isInteger(index) && index >= 0 && index <= 1024;
}

function applySaved(addon, saved) {
  const out = [];
  const cards = saved && typeof saved === 'object' && !Array.isArray(saved) ? saved : {};
  for (const key of Object.keys(cards)) {
    const index = Number(key);
    if (!validIndex(index)) continue;
    const normalized = normalizeControl(cards[key]);
    if (!normalized.ok) continue;
    const result = applyControl(addon, index, normalized.control);
    out.push(Object.assign({ index }, result));
  }
  return out;
}

function list(opts = {}) {
  const addon = loadAddon(opts);
  if (!addon || typeof addon.list !== 'function') {
    return { ok: false, error: 'the NVIDIA control addon is not available', cards: [] };
  }
  try {
    const answer = addon.list();
    if (answer && typeof answer === 'object') return Object.assign({ ok: false, cards: [] }, answer);
    return { ok: false, error: 'the NVIDIA control addon gave no answer', cards: [] };
  } catch (e) {
    return { ok: false, error: e.message, cards: [] };
  }
}

module.exports = { FILE, candidates, loadAddon, normalizeControl, applyControl, applySaved, list, validIndex };
