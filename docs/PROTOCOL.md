# Evaluation protocol (frozen before the final test run)

Data: public CWRU Bearing Data Center recordings (drive-end accelerometer, SKF 6205 bearing), NumPy copy
`srigas/CWRU_Bearing_NumPy`. Windows of 0.34 s: 16384 samples at 48 kHz, 4096 samples at 12 kHz.

## Roles of the data

| Set | Speeds | Channel | Classes | Used by |
|---|---|---|---|---|
| dev (30 % of the windows, random) | 1730, 1750 rpm | 48 kHz | all | design and tuning only |
| factory | 1730, 1750 rpm | 48 kHz | normal, inner race, outer race | training model v1 |
| device memory (40 per known class) | 1730, 1750 rpm | 48 kHz | normal, inner race, outer race | half replay (learner), half audit (guardian only) |
| lesson (5 per class = 20) | 1730, 1750 rpm | 48 kHz | all four, **ball is new** | learner |
| test 1 | 1772, 1797 rpm | 48 kHz | all | final evaluation only |
| test 2 | 1772, 1797 rpm | 12 kHz (other acquisition) + 28-mil size never seen | all | final evaluation only |

Ball faults never appear in factory data: model v1 cannot recognise them. The question is whether the device
learns them from 20 labelled windows, on its own CPU, without forgetting the rest and without false alarms.

## What was tuned, and on what

The front end (features), the head (linear vs. MLP) and the learner settings (`pl_learn_default`) were chosen
on the dev set and on a speed-shift check that uses only the training speeds (train at 1730, test at 1750 and
vice versa: `tools/dev_shift.py`).

Disclosure: before this protocol was frozen, test 1 was evaluated twice: once with the first prototype
(MLP head, 14 features) and once in a side check that compared a linear and an MLP head
(scikit-learn logistic regression). That check informed the choice of a linear head. Test 2 was evaluated once
with the first prototype only. No number of either test was used after that.

## Final run

`python3 tools/eval_offline.py --seeds 5`: five different draws of lesson, memory and dev. One run, reported
as it comes out, in `docs/results_offline.json`.
