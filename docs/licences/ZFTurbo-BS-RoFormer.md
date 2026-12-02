# ZFTurbo's 4-stem BS-RoFormer: licence evidence

KITNAP's first AI model (drum separation) is ZFTurbo's 4-stem BS-RoFormer, converted to ONNX
(drums only) by `tools/export_drums.py`. This page collects where its licence comes from, for a
lawyer to check. Gathered on 2 December 2026 from the repository itself (git history) and its web
pages; each point has a link and, where one exists, an independent archived copy (Wayback Machine).

## The model KITNAP uses

- File: `model_bs_roformer_ep_17_sdr_9.6568.ckpt`, with config `config_bs_roformer_384_8_2_485100.yaml`
- Download: https://github.com/ZFTurbo/Music-Source-Separation-Training/releases/download/v1.0.12/model_bs_roformer_ep_17_sdr_9.6568.ckpt
- SHA-256: `3e9daecd70aaed5b5a0d1f861cc4d77eaa45afb3fc6301b1cf32c1be0f5868fb`. KITNAP's build
  (`cmake/KitnapAI.cmake`) downloads exactly this file and refuses any other.

## 1. The repository is MIT, by ZFTurbo himself

- Repository: https://github.com/ZFTurbo/Music-Source-Separation-Training (GitHub shows "MIT license"
  in its sidebar).
- Its `LICENSE` file, verbatim:

  > MIT License
  >
  > Copyright (c) 2024 Roman Solovyev (ZFTurbo)
  >
  > Permission is hereby granted, free of charge, to any person obtaining a copy of this software
  > and associated documentation files (the "Software"), to deal in the Software without
  > restriction, including without limitation the rights to use, copy, modify, merge, publish,
  > distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
  > Software is furnished to do so, subject to the following conditions:
  >
  > The above copyright notice and this permission notice shall be included in all copies or
  > substantial portions of the Software.
  >
  > THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, [...]

- Added by Roman Solovyev on **4 November 2024** (commit `6149a22`, "Create LICENSE"). It hasn't
  changed since.
- Archived copy: http://web.archive.org/web/20260306151535/https://github.com/ZFTurbo/Music-Source-Separation-Training/blob/main/LICENSE

## 2. The model was published by ZFTurbo, in that MIT repository, after the licence

- Release **v1.0.12, "BS Roformer MUSDB18HQ"**, published by ZFTurbo on **28 November 2024**, three
  weeks after the MIT licence was added; tag commit `aef04b2e52fb3beaf25e333199f5a7236e628e7b`, which
  contains the MIT `LICENSE` file. Release notes: "BS Roformer model trained on MUSDB18HQ dataset".
  https://github.com/ZFTurbo/Music-Source-Separation-Training/releases/tag/v1.0.12
  (archived: http://web.archive.org/web/20260831203137/https://github.com/ZFTurbo/Music-Source-Separation-Training/releases/tag/v1.0.12)
- The repository's list of pre-trained models (`docs/pretrained_models.md`) lists it as "BS Roformer"
  with these weights, without naming another author (models by others are marked "by ..."). It was
  added the same day, commit `3022f89` "BS Roformer model trained on MUSDB18HQ dataset was added.",
  by ZFTurbo's other git name (`user-miner1`, the same e-mail address as Roman Solovyev's commits).
  (archived: http://web.archive.org/web/20261122191057/https://github.com/ZFTurbo/Music-Source-Separation-Training/blob/main/docs/pretrained_models.md)

## 3. What is not stated anywhere

- **No separate licence for the weights.** The MIT text covers "this software and associated
  documentation files"; neither the release, the README nor the model list says whether the weights
  fall under it, or gives them another licence. That they're MIT follows from being published by
  the author, in his MIT repository, as part of it, but it's an inference, not a statement.
- **The training data is non-commercial.** The model list says: "Models in this list were trained
  only on MUSDB18HQ dataset (100 songs train data)." MUSDB18-HQ's terms
  (https://zenodo.org/records/3338373, licence "Other (Non-Commercial)"):

  > MUSDB18HQ is provided for educational purposes only and the material contained in them should
  > not be used for any commercial purpose without the express permission of the copyright holders.

  SigSep, who publish it, add that "the tracks can only be used for academic purposes"
  (https://sigsep.github.io/datasets/musdb.html). Part of its songs are CC BY-NC-SA. Neither page
  says anything about models trained on it. Whether selling a product that contains a model trained
  on this data counts as commercial use of "the material" is the open legal question.

## Ways to settle it

1. **Ask ZFTurbo** (a GitHub issue on the repository, or the e-mail address in its commits) to
   confirm in writing that the v1.0.12 BS-RoFormer weights are MIT and may be used in a paid
   product. That settles point 3's first half; the MUSDB18-HQ question stays with the lawyer.
2. **Replace the model** with a drum separation model trained only on material that may be used
   commercially, the way KITNAP's own drum split model was (`training/drumsplit`: StemGMD, CC BY
   4.0, and drumless music KITNAP's maker owns). That removes the MUSDB18-HQ question entirely.

The other parts KITNAP builds on are unambiguous: the BS-RoFormer code used to rebuild the model
for the export (lucidrains/BS-RoFormer, MIT, Phil Wang), ONNX Runtime (MIT, Microsoft), and KITNAP's
own drum split model (trained on CC BY 4.0 data and its maker's own material). See
`Resources/Credits.txt`.
