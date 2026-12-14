# SynapSense website

The project's demo site: a static page (HTML, CSS and a little JavaScript, no build step)
with four tabs: Product specifications, Technical overview, Design decisions, Testing.

| File | What it is |
|---|---|
| `index.html` | All the text, the team names and the four tabs |
| `assets/style.css` | Layout and colours (light and dark) |
| `assets/site.js` | Tabs, the cover texture, the two simulation charts, and the `MEDIA` list for videos and photos |
| `assets/trace-data.js` | 34 s of a real shake test (`data/recordings/2026-12-06_phone_shake_tests.csv`), used for the opening texture |
| `assets/sim-data.js` | The two simulation charts: the board's self-test motion (model alert) and strong shaking then rest recorded on the wrist (backup rule, watch asks, no answer), both run through the firmware's detector and two-step alert code at the board's run times |
| `assets/enclosure-exploded.png` | Case assembly render |
| `assets/dashboard.jpg` | The web dashboard during the simulated test, with live values |
| `assets/nrf-alert.png` | An alert in nRF Connect on an iPhone (`E,7,583838,100`), cropped from a phone screen recording, alert highlighted |
| `media/demo.mp4` | The demo video: a simulated seizure, the backup rule with no answer, and the backup rule answered (the dashboard with the watch's LED in the corner) |
| `media/two-step-alert.mp4`, `media/two-step-answer.mp4` | The demo's two backup-rule parts on their own, for the two-step alert section |
| `SynapSense_User_Guide.pdf` | The one-page user guide: setup, the lights, what happens during a seizure, specifications |
| `media/watch.jpg`, `media/inside.jpg` | Photos of the assembled watch and of the inside of the case (metadata removed) |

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
2. Merge to `main`. The workflow `.github/workflows/pages.yml` publishes `website/`, with
   the dashboard `web/index.html` copied to `dashboard/`, on
   every change to it (or run it by hand from the **Actions** tab).
3. The address is shown in the workflow run and under Settings → Pages, usually
   `https://<owner>.github.io/<repository>/`.

Pages is free for public repositories. For a private repository it needs GitHub Pro
(included in the GitHub Student Developer Pack).
