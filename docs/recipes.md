# Recipes

`kit/hk_recipe.h` keeps sets of values on the panel, sends one set to the PLC together, and checks
that the PLC holds it. `examples/batch` is a machine that uses it, with a page to edit, send, take back
from the PLC and exchange with a USB stick.

```c
#include "../../kit/hk.h"
#include "../../kit/hk_recipe.h"

static const HkRcpItem ITEMS[] = {
    /* label      unit  address       decimals  min  max   first value (as the PLC holds it) */
    { "TEMP",     "C",  { 'D', 102 }, 1,        0,   1500, 600 },      /* 600 = 60.0 */
    { "WATER",    "L",  { 'D', 511 }, 1,        0,   5000, 1000 },
};

/* setup(), after plc_watch(): */  recipe_start(ITEMS, 2, 5, 510);    /* 5 recipes; D510 = the number register */
/* the keypad's result: */         recipe_set(r, i, v); recipe_save();  /* r and i count from 0 */
/* a button: */                    recipe_send(r);
/* tick(): */                      HkRcpState s; recipe_state(&s);      /* SENDING, SENT or FAILED, and why */
```

Every address, the number register too, must also be in the app's `plc_watch()` list. Values are 16-bit
signed words and bits. The limits are per item: `recipe_set()` refuses a value outside them, and so
does a CSV.

## The PLC must look at the number register

The panel writes a recipe in this order:

1. the number register (D510 here) = 0
2. all values, addresses in a row as one block
3. reads everything back and compares
4. the number register = the recipe's number, **1 for the first**, only when all of it was right

A cable pulled between 1 and 4 leaves D510 = 0, possibly with some new and some old values beside it. So
**the PLC's program must start a batch only while D510 is not 0**:

```
LD   X0         the start button
AW<> D510 K0    a whole recipe is there
OUT  M110       a bit of your own: start the batch
```

Sending while a batch runs changes its values at once. If that matters, let the PLC copy them to
registers of its own when it starts, or keep the send button dead while the machine runs.

`recipe_loaded()` says which recipe the PLC has (0 = none or half of one, -1 = no answer), and
`recipe_in_plc(r)` whether the values in the PLC are exactly those of recipe `r`: someone may have
changed one by hand since.

## Where they are kept

On the panel's flash, `/user_data/hmikit/<app>.recipes` (`kit/hk_store.h`): a new file is written and
synced before it takes the old one's name, so a power cut leaves the old recipes or the new ones. The
content before the last save stays as `.bak`, and is used when the file is damaged (which is then kept as
`.damaged`).

**Show `recipe_health()` to the operator.** Without it the panel would offer old or made-up values that
look like any others:

| It says | What is on the screen |
|---|---|
| `RCP_KEPT` | the recipes as they are on the flash, or a first start with nothing kept yet |
| `RCP_OLDER` | the file was damaged: the recipes from before the last save |
| `RCP_LOST` | both copies were damaged, or do not fit this program: the items' **first values** |
| `RCP_UNSAVED` | the last save failed: what was changed is gone when the panel restarts |

A save that works makes it `RCP_KEPT` again. `examples/batch` has the words in Thai, in red under the
buttons.

Columns are found by their label, so a new version of the program with one item more keeps the old
recipes, and a renamed label starts with its first value again.

## Editing them in Excel

```c
usb_export("RECIPE", recipe_csv, NULL);              /* RECIPE_20261217_134500.csv on the stick */
usb_import("RECIPE.csv", recipe_read_csv, NULL);     /* reads that name back */
```

The file has one line of labels and one line a recipe. Save it as **RECIPE.csv** and as **CSV UTF-8**.
The whole file is taken or nothing of it. A refusal has a reason for the operator: `recipe_why(&w)`
gives a code, the line, the item and the text in question (`examples/batch/page_recipe.h` has the Thai
words for all nine). A column the file lacks keeps its values, and fewer lines change only the first
recipes.

## What was tested (SK-102QS-G and a FAs PLC, 2026-12-17)

| What | Result |
|---|---|
| Send six values | 147 ms with the read-back, equal to a read from the PC |
| 16 sends cut at different moments | every incomplete one left D510 = 0 (once with a real mix: one value new, the next old); every complete one had the number |
| PLC silent before sending | reported after 4 s, nothing changed in the PLC |
| Save after an edit | 2 to 3 ms; there after `kill -9`, after three restarts without a sync and after a real power cut |
| 20 restarts in the middle of saving without a pause (about 5,100 saves) | each time the last save, whole |
| One byte of the file changed | the recipes from before the last save, and the panel says so; also with both copies damaged (the first values) and with a save that fails |
| 13 CSV files | 2 good ones read right (another column order, part of the recipes, Thai names); 11 bad ones refused, the saved file unchanged: a value too high, one too low, text for a number, too many decimals, six recipes for five, quotes, semicolons for commas, Thai in the old Windows code page, UTF-16, an empty file, a picture |
| Export | 5 recipes in 39 ms |

Not tested: a PLC that does not know block writes (the kit then writes one value at a time), and the
PLC rung above.
