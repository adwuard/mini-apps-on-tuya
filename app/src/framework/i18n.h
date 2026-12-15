/**
 * @file i18n.h
 * @brief UI language switch + zh/en string table.
 *
 * Chinese literals are the lookup keys: write L("中文") at draw time and the
 * helper returns the English text when the system language is English.
 * Default language is English; the choice persists in KV.
 */

#ifndef MA_I18N_H
#define MA_I18N_H

typedef enum { MA_LANG_EN = 0, MA_LANG_ZH = 1 } ma_lang_t;

/** Load the persisted language (missing key = English). */
void ma_i18n_init(void);

ma_lang_t ma_lang_get(void);

/** Switch the UI language and persist the choice. */
void ma_lang_set(ma_lang_t lang);

/** Look up the English form of a Chinese literal; unknown keys pass through. */
const char *ma_tr(const char *zh);

#define L(s) ma_tr(s)

#endif /* MA_I18N_H */
