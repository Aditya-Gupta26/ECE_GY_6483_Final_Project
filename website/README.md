# SynapSense website

The project's demo site: a static page (HTML, CSS and a little JavaScript, no build step)
with four tabs: Product specifications, Technical overview, Design decisions, Testing.

| File | What it is |
|---|---|
| `index.html` | All the text, the team names and the four tabs |
| `assets/style.css` | Layout and colours (light and dark) |
| `assets/site.js` | Tabs, the opening texture, the alert replay, and the `MEDIA` list for videos and photos |
| `assets/trace-data.js` | 34 s of the real shake test (`data/recordings/2026-12-06_phone_shake_tests.csv`, board time 1722–1756 s) used by the replay and the opening texture |
| `assets/enclosure-exploded.png` | Case assembly render |
| `assets/dashboard.jpg` | Screenshot of the web dashboard's demo alert |

## Preview on your computer

```sh
cd website && python3 -m http.server 8000
```

Then open http://localhost:8000.

## Adding videos and photos

Every grey box with a play or camera icon is a slot. Open `assets/site.js` and fill in the
`MEDIA` list at the top, for example:

```js
'demo': 'https://youtu.be/XXXXXXXXXXX',
'photo-wrist': 'media/wrist.jpg',
```

- **YouTube** (unlisted is fine) or **Google Drive** ("anyone with the link") links are
  embedded as players.
- **Files** go in `website/media/` and are referenced as `media/<name>`. Videos can be
  `.mp4` or `.webm`, photos `.jpg` or `.png`. GitHub refuses files over 100 MB, so put
  long videos on YouTube.

The slot names are listed next to the `MEDIA` entries, with the tab each one appears in.

## Publishing on GitHub Pages (free)

1. On GitHub: **Settings → Pages → Build and deployment → Source: GitHub Actions**.
2. Merge to `main`. The workflow `.github/workflows/pages.yml` publishes `website/` on
   every change to it (or run it by hand from the **Actions** tab).
3. The address is shown in the workflow run and under Settings → Pages, usually
   `https://<owner>.github.io/<repository>/`.

Pages is free for public repositories. For a private repository it needs GitHub Pro
(included in the GitHub Student Developer Pack).
