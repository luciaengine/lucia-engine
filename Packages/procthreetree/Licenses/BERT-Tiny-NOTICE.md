TreeGen English tree prompt model

english.bin is a modified version of Google's BERT-Tiny.
Source https://huggingface.co/google/bert_uncased_L-2_H-128_A-2
Revision 30b0a37ccaaa32f332884b96992754e246e48c5f
Licensed under the Apache License, Version 2.0 (LICENSE-2.0.txt).

TreeGen modifications include vocabulary and sequence pruning, merged token type
and positional embeddings, removal of pretraining heads, supervised fine-tuning
on generated English descriptions of TreeGen recipes, tree-specific token,
donor and continuous parameter predictions, per-row int8 quantization and
a custom binary format.
See scripts/tree-prompt for training code. No external service runs inference.
