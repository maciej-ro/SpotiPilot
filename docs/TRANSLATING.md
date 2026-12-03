# Translating the website

Every text on the website lives in **one file**: [`website/assets/i18n.js`](../website/assets/i18n.js).
`index.html` contains only the Polish defaults and `data-i18n` keys. `app.js` swaps the texts at runtime.

## Adding a language

1. Open `website/assets/i18n.js`.
2. Copy the whole `en: { ... }` block and paste it below it with a new two-letter code, for example `de: { ... }`.
3. Change the fields:
   - `name`: the label on the language switch, e.g. `"DE"`,
   - `locale`: e.g. `"de-DE"`,
   - `panel`: keep `"panel/en/"` unless you also add a translated web-panel preview,
   - `strings`: translate the values and **keep the keys**.
4. Open `index.html`. The new language appears in the switch automatically.

```js
de: {
  name: "DE",
  locale: "de-DE",
  panel: "panel/en/",
  strings: {
    "nav.features": "Funktionen",
    "hero.your_music_one_hand": "Deine Musik.<br><em>In einer Hand.</em>",
    // ...
  }
},
```

## How the language is chosen

The first match wins:

1. `?lang=xx` in the URL,
2. the language the visitor picked earlier (saved in `localStorage`),
3. the browser language,
4. `defaultLang` (`pl`).

## Notes

- **Values are HTML,** so `<b>`, `<code>`, `<a>`, `<br>` and `<em>` are allowed.
- **Missing keys** fall back to `fallbackLang` (`en`), so you can translate gradually.
- **Texts used by the animations** (the remote demo) are the `js.*` keys at the end of each block.
- **Attributes** such as `title`, `aria-label` and `meta description` are translated through `data-i18n-attr="attr:key"`.
- **GitHub links** are set in [`website/assets/config.js`](../website/assets/config.js), not in the translations.

## Publishing changes

`index.html` loads the assets with a version suffix (`style.css?v=6.4.2`, `i18n.js?v=6.4.2`, …).
After you change any file in `assets/`, bump that number in `index.html`, so visitors' browsers fetch the new files instead of cached ones.
