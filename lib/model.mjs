import { extractCaretContext } from './context.mjs';
import { sampleLabels, segmentLabels } from './labels.mjs';
import {
  bucketCount, candidateFeatures, embeddingWidth, hasCompositionNeighbors, modelContextLines, trainingFeatures,
} from './model-features.mjs';
import { productContext } from './product.mjs';
import { scoringGroups } from './ranking.mjs';

export { modelContextLines };

const format = 'cat-japanese-input-context-model';
const unicodeVersion = '17.0.0';
const firstWidth = 64;
const secondWidth = 32;
const learningRate = 0.05;
const modes = ['conversion', 'prediction'];

const contextLengths = new Map([[1, 3], [2, 7]]);
const inputWidth = lineCount => (lineCount + 7) * embeddingWidth + lineCount * 5 + 6;
// The insertion order also defines the CATJINT8 scale and weight layout.
const parameterLengths = lineCount => ({
  embedding: bucketCount * embeddingWidth,
  firstWeights: inputWidth(lineCount) * firstWidth,
  firstBias: firstWidth,
  secondWeights: firstWidth * secondWidth,
  secondBias: secondWidth,
  conversion: secondWidth,
  prediction: secondWidth,
});

function requireDictionaryHash(hash) {
  if (typeof hash !== 'string' || !/^[0-9a-f]{64}$/u.test(hash)) {
    throw new TypeError('Provide the lowercase dictionary SHA-256 digest.');
  }
}

function dense(input, weights, bias) {
  const output = new Float64Array(bias.values.length);
  for (let row = 0; row < output.length; row++) {
    const offset = row * input.length;
    let sum = 0;
    for (let i = 0; i < input.length; i++) sum += weights.values[offset + i] * input[i];
    output[row] = Math.max(0, sum * weights.scale + bias.values[row] * bias.scale);
  }
  return output;
}

function forward(model, mode, features) {
  const { values, scale } = model.embedding;
  const input = new Float64Array(features.groups.length * embeddingWidth + features.scalars.length);
  for (const [field, ngrams] of features.groups.entries()) {
    const offset = field * embeddingWidth;
    for (const [bucketOffset, weight] of ngrams) {
      for (let i = 0; i < embeddingWidth; i++) input[offset + i] += values[bucketOffset + i] * weight;
    }
    for (let i = 0; i < embeddingWidth; i++) input[offset + i] *= scale;
  }
  input.set(features.scalars, input.length - features.scalars.length);
  const hidden1 = dense(input, model.firstWeights, model.firstBias);
  const hidden2 = dense(hidden1, model.secondWeights, model.secondBias);
  const head = model[mode];
  const score = head.scale * hidden2.reduce((sum, value, i) => sum + head.values[i] * value, 0);
  return { input, hidden1, hidden2, score };
}

function projectBackward(weights, activations, outputDerivative, hadRelu) {
  const inputDerivative = new Float64Array(activations.length);
  for (const [row, derivative] of outputDerivative.entries()) {
    // Inactive ReLUs contribute nothing to any input or parameter.
    if (derivative === 0) continue;
    const offset = row * activations.length;
    for (let i = 0; i < activations.length; i++) {
      inputDerivative[i] += weights[offset + i] * derivative;
    }
  }
  if (hadRelu) {
    for (let i = 0; i < activations.length; i++) {
      if (activations[i] <= 0) inputDerivative[i] = 0;
    }
  }
  return inputDerivative;
}

function updateDense(weights, bias, activations, outputDerivative, step) {
  for (const [row, derivative] of outputDerivative.entries()) {
    if (derivative === 0) continue;
    const offset = row * activations.length;
    const delta = step * derivative;
    bias[row] -= delta;
    for (let i = 0; i < activations.length; i++) weights[offset + i] -= delta * activations[i];
  }
}

function updateGroup(model, { sample, group, lines, positives }) {
  const { mode } = sample;
  const features = trainingFeatures(sample, group, lines);
  const states = features.map(input => forward(model, mode, input));
  const peak = Math.max(...states.map(state => state.score));
  const positivePeak = Math.max(...states.filter((_, i) => positives[i]).map(state => state.score));
  const all = states.map(state => Math.exp(state.score - peak));
  const positive = states.map((state, i) => positives[i] ? Math.exp(state.score - positivePeak) : 0);
  const total = all.reduce((sum, value) => sum + value, 0);
  const positiveTotal = positive.reduce((sum, value) => sum + value, 0);
  const loss = peak - positivePeak + Math.log(total) - Math.log(positiveTotal);
  if (!Number.isFinite(loss)) throw new Error('Training produced a nonfinite loss.');
  // Compute gradients against the same parameter snapshot for the entire group.
  const head = model[mode].values;
  const gradients = states.map(({ input, hidden1, hidden2 }, i) => {
    const output = all[i] / total - positive[i] / positiveTotal;
    const second = hidden2.map((value, j) => value > 0 ? head[j] * output : 0);
    const first = projectBackward(model.secondWeights.values, hidden1, second, true);
    const features = projectBackward(model.firstWeights.values, input, first, false);
    return { output, second, first, features };
  });

  for (const [i, { output, second, first, features: inputDerivative }] of gradients.entries()) {
    const { input, hidden1, hidden2 } = states[i];
    for (let j = 0; j < hidden2.length; j++) head[j] -= learningRate * output * hidden2[j];
    updateDense(model.secondWeights.values, model.secondBias.values, hidden1, second, learningRate);
    updateDense(model.firstWeights.values, model.firstBias.values, input, first, learningRate);
    for (const [field, ngrams] of features[i].groups.entries()) {
      for (const [bucketOffset, weight] of ngrams) {
        for (let j = 0; j < embeddingWidth; j++) {
          model.embedding.values[bucketOffset + j] -=
            learningRate * weight * inputDerivative[field * embeddingWidth + j];
        }
      }
    }
  }
  return loss;
}

function trainingGroups(samples, lineCount) {
  const groups = [];
  for (const sample of samples) {
    const eligible = scoringGroups(sample);
    const labels = sampleLabels(sample);
    const context = sample.inputHistory !== undefined ? productContext(sample, lineCount) : null;
    const caret = context ? null : extractCaretContext(sample);
    for (const group of eligible) {
      const { segmentIndex, candidateIndices } = group;
      const segment = sample.segments[segmentIndex];
      const correct = segmentLabels(labels, sample.mode, segmentIndex);
      const positives = candidateIndices.map(index => correct.has(segment.candidates[index].value));
      if (!positives.includes(true)) continue;
      const lines = context ? context(segmentIndex).lines :
        modelContextLines(sample, segmentIndex, caret, lineCount);
      if (lines) groups.push({ sample, group, lines, positives });
    }
  }
  return groups;
}

function randomGenerator(seed) {
  let state = seed;
  return () => {
    state = (Math.imul(state, 1_664_525) + 1_013_904_223) >>> 0;
    return state / 0x1_0000_0000;
  };
}

function initialize(random, lineCount) {
  const amplitude = {
    embedding: 0.15,
    firstWeights: Math.sqrt(6 / inputWidth(lineCount)),
    secondWeights: Math.sqrt(6 / firstWidth),
    conversion: Math.sqrt(3 / secondWidth),
    prediction: Math.sqrt(3 / secondWidth),
  };
  return Object.fromEntries(Object.entries(parameterLengths(lineCount)).map(([name, length]) => {
    const limit = amplitude[name];
    const values = new Float32Array(length);
    if (limit) {
      for (let i = 0; i < length; i++) values[i] = (2 * random() - 1) * limit;
    }
    return [name, { values, scale: 1 }];
  }));
}

function quantize({ values }) {
  let peak = 0;
  for (const value of values) peak = Math.max(peak, Math.abs(value));
  if (!Number.isFinite(peak)) throw new Error('Training produced nonfinite parameters.');
  const scale = peak ? peak / 127 : 1;
  const quantized = new Int8Array(values.length);
  for (let i = 0; i < values.length; i++) quantized[i] = Math.round(values[i] / scale);
  return { scale, values: Buffer.from(quantized.buffer).toString('base64') };
}

/** Trains candidate-group softmax and exports a dictionary-bound INT8 model. */
export function trainModel(samples, { dictionarySha256, epochs = 5, seed = 42 } = {}) {
  requireDictionaryHash(dictionarySha256);
  if (!Number.isSafeInteger(epochs) || epochs < 1 || !Number.isInteger(seed) || seed < 0 || seed > 0xffff_ffff) {
    throw new TypeError('Training needs a positive epoch count and an unsigned 32-bit seed.');
  }
  const useCaretLines = samples.some(sample =>
    (sample.mode !== 'prediction' || sample.inputHistory === undefined) &&
    (sample.followingContext != null || sample.visibleContext?.length || hasCompositionNeighbors(sample)));
  const version = useCaretLines ? 2 : 1;
  const lineCount = contextLengths.get(version);
  const groups = trainingGroups(samples, lineCount);
  if (!groups.length) throw new Error('No aligned, scorable training group has a positive candidate.');
  const trainedModes = modes.filter(mode =>
    groups.some(group => group.sample.mode === mode && group.positives.includes(false)));

  const random = randomGenerator(seed);
  const model = initialize(random, lineCount);
  let firstEpochLoss;
  let lastEpochLoss;
  for (let epoch = 0; epoch < epochs; epoch++) {
    for (let i = groups.length - 1; i > 0; i--) {
      const j = Math.floor(random() * (i + 1));
      [groups[i], groups[j]] = [groups[j], groups[i]];
    }
    let loss = 0;
    for (const group of groups) loss += updateGroup(model, group);
    lastEpochLoss = loss / groups.length;
    firstEpochLoss ??= lastEpochLoss;
  }
  return {
    format, version, unicodeVersion, dictionarySha256, trainedModes,
    parameters: Object.fromEntries(Object.entries(model).map(([name, value]) => [name, quantize(value)])),
    training: { seed, epochs, learningRate, groups: groups.length, firstEpochLoss, lastEpochLoss },
  };
}

function readParameter(parameter, length, name) {
  if (!parameter || typeof parameter.values !== 'string' ||
      parameter.values.length !== 4 * Math.ceil(length / 3) ||
      !Number.isFinite(parameter.scale) || parameter.scale <= 0 ||
      !Number.isFinite(Math.fround(127 * parameter.scale))) {
    throw new Error('Invalid model parameter ' + name + '.');
  }
  const bytes = Buffer.from(parameter.values, 'base64');
  const values = new Int8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (values.length !== length || bytes.toString('base64') !== parameter.values || values.includes(-128)) {
    throw new Error('Invalid model parameter ' + name + '.');
  }
  return { values, scale: parameter.scale };
}

/** Decode each parameter once in wire order, independent of the JSON key order. */
export function decodeModel(data, { dictionarySha256 } = {}) {
  requireDictionaryHash(dictionarySha256);
  const lineCount = contextLengths.get(data?.version);
  if (!lineCount || data.format !== format || data.unicodeVersion !== unicodeVersion) {
    throw new Error('Unsupported model format or Unicode version.');
  }
  if (data.dictionarySha256 !== dictionarySha256) throw new Error('Model dictionary hash mismatch.');
  if (!Array.isArray(data.trainedModes) || data.trainedModes.some(mode => !modes.includes(mode)) ||
      new Set(data.trainedModes).size !== data.trainedModes.length) {
    throw new Error('Invalid model modes.');
  }
  const lengths = parameterLengths(lineCount);
  if (Object.keys(data.parameters ?? {}).length !== Object.keys(lengths).length) {
    throw new Error('Invalid model parameter list.');
  }
  const parameters = Object.fromEntries(Object.entries(lengths).map(([name, length]) =>
    [name, readParameter(data.parameters[name], length, name)]));
  return { version: data.version, dictionarySha256, lineCount, parameters, trainedModes: new Set(data.trainedModes) };
}

/** Loads validated weights and returns the scorer used by fixed-candidate evaluation. */
export function loadModel(data, options) {
  const { lineCount, parameters: model, trainedModes } = decodeModel(data, options);
  function score(input, lines = extractCaretContext(input.sample), { prepared = false } = {}) {
    const { sample, segmentIndex } = input;
    if (!trainedModes.has(sample.mode)) return 0;
    const features = candidateFeatures(input,
      prepared ? lines : modelContextLines(sample, segmentIndex, lines, lineCount));
    return forward(model, sample.mode, features).score;
  }
  score.supportsMode = mode => trainedModes.has(mode);
  score.contextLineCount = lineCount;
  return score;
}
