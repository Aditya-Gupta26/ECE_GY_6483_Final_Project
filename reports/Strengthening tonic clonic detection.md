# Stop SynapSense mistaking toothbrushes for seizures

SynapSense should keep its intensity-times-rhythm core but stop alerting about 4 s into any vigorous rhythm. It should require 10–20 s of sustained rhythm, as every validated wrist detector does, and then let other evidence speed the alert up or hold it back. None of the team's three ideas is safe as a required condition. A tonic (stiffening) phase comes before most convulsions, but the wrist sees it as a change in forearm posture, not silence, and only about a quarter of filmed seizures show the full textbook sequence. A fall cannot be required, because the seizures most likely to kill happen in bed. No fixed frequency band separates clonic jerks from tooth brushing at about 4.3 Hz. Each idea still earns a place as weighted evidence. A tonic-style posture step and a resting context should shorten the confirmation time. Frequency analysis should track how the dominant frequency *changes*, because clonic jerks slow down steadily in a way healthy people cannot imitate, and a 2018 review found that no movement sensor used this yet. Tooth brushing caused 69% of false alarms in the newest study of a commercial wristband that also carries a sweat sensor. So when an episode looks like brushing (forearm raised, dominant axis switching, steady frequency), its alert should wait until clonic slowing or immediate post-seizure stillness confirms it, rather than being suppressed. The course brief asks for exactly this staged design: candidate and confirmation stages in §4, and in §5 "persistence and sequence", sensor-quality checks, a two-stage alert and hysteresis. Its own references put realistic wrist performance at about 90% sensitivity with 0.1–1.7 false alarms a day for generalized and focal-to-bilateral tonic-clonic seizures. These are the only seizure types with guideline support. Falls, device removal, clipping, dropouts and low battery belong in separate event types. The hardest constraint is data, not compute. The team's only positive test, shaking the board by hand, is itself a documented false-alarm trigger. Every change below therefore needs scripted and synthetic tonic-clonic sequences plus many hours of brushing and daily-life recordings, and the one-page PDF should describe the result as an unvalidated proof of principle.

*On sources:* "not peer-reviewed" marks conference abstracts, theses, preprints, patents, and vendor or community pages. "Search summary" means the figure was seen only in a search-engine excerpt and the full text was not checked. Threshold values proposed in this report are starting points for tuning, not published values, unless a citation says otherwise.

## A convulsion lasts about a minute, and the wrist sees mostly its clonic half

### Phase timing varies more than the textbook suggests

A tonic-clonic seizure has two motor phases. In the **tonic** phase the muscles stiffen and the limbs lock in a posture. In the **clonic** phase the limbs jerk rhythmically. A generalized tonic-clonic seizure (GTCS) involves both brain hemispheres from the start. A focal-to-bilateral tonic-clonic seizure (FBTCS, formerly "secondarily generalized") begins in one brain region, often with staring, fumbling or head turning, and then spreads to both sides. The best timing data come from epilepsy monitoring units (EMUs), hospital wards that film patients while recording their EEG.

In 181 GTCS from 70 adults, the tonic phase lasted a **median 20 s (range 4–60 s)** and the whole convulsion a **median 67 s (range 16–324 s)**. The seizure on EEG lasted a median 114 s ([Kuo 2016](https://pmc.ncbi.nlm.nih.gov/articles/PMC4783192)). A sponsored multicenter study measured tonic phases of 13–14 s and clonic phases of 39 s. It found that over 94% of seizures passed from tonic to clonic without a pause, but it was published only as a conference abstract ([Cavazos 2016, AES abstract, not peer-reviewed](https://aesnet.org/abstractslisting/semiological-characteristics-of-generalized-tonic-clonic-seizures-assessed-with-video-eeg-and-semg)). The textbook order is still not guaranteed: in 120 filmed GTCS, **only 27% showed all five defined phases**, and phase durations were "highly variable" ([Theodore 1994](https://pubmed.ncbi.nlm.nih.gov/8058138/)). In FBTCS the focal lead-in adds time that the wrist barely notices. The Epi-Care wrist accelerometer alarmed a mean 55 s after focal onset but 33 s after generalization ([Beniczky 2013](https://onlinelibrary.wiley.com/doi/10.1111/epi.12120)).

| Phase | Typical duration | What the body does | What a wrist IMU records |
|---|---|---|---|
| Focal lead-in (FBTCS only) | Roughly 20–60 s, highly variable | Staring, fumbling (automatisms), head and eye turning | Irregular low-level movement that looks like ordinary activity |
| Tonic | Median 13–20 s (range 4–60 s) | Limbs stiffen, extend or flex, and lock; often asymmetric | A step in the gravity direction (forearm orientation), then a hold with little dynamic acceleration, possibly with fine vibration |
| Vibratory transition | A few seconds (never well measured) | Tremor that coarsens, described as about 8 Hz falling to about 4 Hz | Small-amplitude oscillation at the top of the clonic band |
| Clonic | Roughly 30–60 s | Rhythmic jerks starting near 5 Hz and slowing to one every 1–3 s | Strong rhythmic acceleration and rotation whose dominant frequency falls; the final jerks fall below 1.5 Hz |
| Postictal | Immobility median 53 s, mean 167 s, up to about 50 min | Unresponsive and usually still; a minority agitated | Near-total stillness that begins when the jerking stops |

The durations come from Kuo 2016 and the Cavazos abstract. The vibratory frequencies come from a non-peer-reviewed clinical reference ([MedLink, search snippet](https://www.medlink.com/articles/generalized-onset-tonic-clonic-seizures)). The wrist descriptions are synthesized from the sources in this section.

### The tonic phase is a posture change, not silence

The tonic phase is mechanically quiet but electrically loud. Accelerometers on patients' limbs show a "block-like" pattern: the arm "undergoes a slow change of posture", and the reading stays within ±1 g because gravity dominates it. The useful content sits at or below about 0.5 Hz, while ordinary movements reach 2–3 g ([Nijsen 2008 PhD thesis, not peer-reviewed as a whole; its chapters are journal papers](https://pure.tue.nl/ws/files/3111794/200811448.pdf)). Surface electromyography (sEMG, skin electrodes that measure muscle electrical activity) sees the same moment as a large, gradually rising burst ([Conradsen 2013](https://pubmed.ncbi.nlm.nih.gov/22999391/)). That is why a biceps sEMG patch alarms at a median of about 9 s ([Halford 2017](https://pmc.ncbi.nlm.nih.gov/articles/PMC5698770)), while motion-based wristbands alarm near 30 s.

The direction of the posture change is not fixed. In one conference abstract, flexion turned into extension in about 64% of joints, but other joints did the opposite or held still ([Baz and Blume 2007, AES abstract, not peer-reviewed](https://aesnet.org/abstractslisting/sequential-tonic-motor-phenomena-of-primary-and-secondarily-generalized-seizures)). In FBTCS one elbow often extends while the other flexes (the "figure-4" sign). Conference slides summarizing the original paper report it in 64% of temporal-lobe cases ([Kotagal slides, not peer-reviewed](https://conference.globalcastmd.com/files/resources/92120%201705%20Kotagal.pdf)). No source found reports wrist acceleration in g or rotation in °/s during the tonic phase of a GTCS, so any tonic threshold the team picks is a starting guess.

### Clonic jerks slow down, and that slowing is hard to fake

Textbook descriptions have clonic contractions starting at about 5 Hz, growing in amplitude as they slow, and ending at roughly one jerk every 1–3 s ([Nijsen 2008 thesis, quoting Lüders and Noachtar](https://pure.tue.nl/ws/files/3111794/200811448.pdf)). Muscle recordings explain the slowing. In 26 GTCS, each clonic burst lasted a nearly constant 0.2 s while the silent gaps between bursts grew exponentially, and 10 healthy volunteers acting out seizures could not reproduce the pattern ([Conradsen 2013](https://pubmed.ncbi.nlm.nih.gov/22999391/)).

Limb accelerometry shows the same thing from the outside. One study measured the dominant frequency in successive 2.56 s blocks and computed its coefficient of variation (spread divided by mean). The median was **52% in epileptic seizures versus 17% in psychogenic nonepileptic seizures** (PNES, seizure-like episodes without epileptic brain activity). A 32% cutoff classified 91% of epileptic and 93% of PNES events correctly ([Bayly 2013](https://pubmed.ncbi.nlm.nih.gov/23647194/)). A 2018 review of movement-based detection noted that "the systematically decreasing frequency of the jerks during the clonic phase has not yet been used in current movement sensors" ([Arends 2018 review](https://onlinelibrary.wiley.com/doi/10.1111/epi.14053)).

Two limits matter for SynapSense. First, the slowing is documented in sEMG and in a small epileptic-versus-PNES comparison. No paper reports the start and end frequency of clonic jerking measured at the wrist. Second, the final jerks fall below the current 1.5 Hz floor (lag 35 at 52 Hz). In one study, a ±2 g wrist watch failed to capture the end-of-seizure jerks at all ([Velez 2016, search summary](https://www.sciencedirect.com/science/article/pii/S1059131116300255)).

Amplitude is the least-known quantity. Published pipelines analyze roughly 0.25–25 Hz, and one found the dominant GTCS spectral components between 4 and 25 Hz in the acceleration magnitude ([Joo 2017](https://pmc.ncbi.nlm.nih.gov/articles/PMC5375767/)). None of the peer-reviewed papers reviewed reports clonic wrist amplitude in g. A WiFi-sensing preprint states that peak limb acceleration during a tonic-clonic seizure "typically exceeds 15 m/s²" ([Korany and Mostofi, arXiv preprint, not peer-reviewed](https://arxiv.org/pdf/2103.13556)). That is about 1.5 g, or roughly 1.1 g RMS for a sinusoid. The team's hand-shake recordings reached **3.5–5.4 g RMS** (team recordings, 2026-12-06), several times that. A threshold tuned so that the shake test passes comfortably could therefore be too high for a real seizure, especially one where the arm is pinned under a blanket or under the body.

### Stillness follows, and the deadliest seizures happen in bed

After the jerking stops, most people lie still. In Kuo's 181 seizures, postictal immobility (no purposeful movement afterwards) lasted a **median 53 s and a mean 167 s, with a maximum of 3,156 s**. It was longer when the EEG went flat afterwards, a sign called postictal generalized EEG suppression (PGES) ([Kuo 2016](https://pmc.ncbi.nlm.nih.gov/articles/PMC4783192)). PGES followed 42% of seizures in that cohort and 72% in another ([Frontiers in Neurology 2021](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2021.669517/epub)). A 2020 Epilepsia study, seen here only through a patient-foundation news summary, found that 20 of 22 convulsions were followed by immobility and 2 by agitation. In that study, an automated "accelerometer silence" measure matched every expert-labeled immobility episode ([CURE Epilepsy summary, not peer-reviewed](https://www.cureepilepsy.org/news/post-ictal-accelerometer-silence-as-a-marker-of-post-ictal-immobility/)). Stillness that begins the moment the jerking stops is therefore strong confirming evidence. Requiring it, however, would add at least 30–60 s and miss roughly 1 seizure in 10.

Sleep is where the stakes are highest. In 3,950 focal seizures from 715 EMU patients, about 35% arose from sleep. Sleep also made temporal, parietal and occipital seizures more likely to become bilateral convulsions ([Ernst 2025](https://epub.ub.uni-muenchen.de/126788/1/PIIS1525505025001349.pdf)). Sudden unexpected death in epilepsy (SUDEP) was sleep-related in 58% and unwitnessed in 86% of 154 cases ([summary of Lamberts 2012](https://Sudepwiki.pathology.jhmi.edu/index.php/Sudden_unexpected_death_in_epilepsy:_people_with_nocturnal_seizures_may_be_at_highest_risk)). The MORTEMUS survey of deaths recorded in monitoring units found a GTCS before every SUDEP, mostly at night. The terminal breathing and heart collapse began within minutes after the seizure ([MORTEMUS, Ryvlin 2013](https://serval.unil.ch/notice/serval:BIB_AE56F6165A92)). A person convulsing in bed is already lying down and does not fall. Injuries are real but uncommon per event: one video-EEG series found fractures or shoulder dislocations in 1.1% of generalized convulsive seizures ([J Neurol 2020, search summary](https://link.springer.com/article/10.1007/s00415-020-10065-5)). No source found reports what fraction of daytime GTCS include a fall.

### One wrist may see a shorter, weaker convulsion

FBTCS are often lopsided. In temporal-lobe epilepsy, the clonic phase ended at different times on the two sides in **59% of seizures**. The side that stopped first was on the same side as the seizure's origin in about 80% ([Trinka 2002](https://pubmed.ncbi.nlm.nih.gov/12391359/)). The instrumented wrist may therefore miss the slow final jerks. In the Epi-Care validation, **all four missed seizures had the sensor arm restrained**: held by nurses twice, under a blanket once, and under the patient once ([Beniczky 2013, manufacturer-hosted full text](https://static1.squarespace.com/static/574d96388259b5de673fe5d2/t/57ab00e9ff7c501b55d8c822/1470824681897/GTCS+detection.+Epilepsia+1-4%2C2013%2CEpi-Care-free.pdf)). Epi-Care placed the sensor on the arm with earlier or stronger convulsions, or otherwise on the non-dominant arm. A study with a sensor on each wrist found that the second sensor helped when one arm was constrained ([Johansson 2019](https://research.chalmers.se/publication/508242/file/508242_Fulltext.pdf)). For SynapSense this argues for three things:

- a moderate rhythm-duration requirement (10–20 s, not the full 30–40 s clonic phase);
- accepting an orientation change in any direction;
- never assuming the late, slow jerks will be visible.

## Validated wrist detectors confirm for 10–20 s and alarm about 30 s in

Published wrist and arm detectors fall into three families:

- **Motion-only systems** look for vigorous or rhythmic movement that persists. Examples are Epi-Care, the open-source OpenSeizureDetector and Melbourne's research pipeline.
- **Machine-learning systems** compute dozens of features on 10–30 s windows. Some add electrodermal activity (EDA, the sweat-driven rise in skin conductance during a stress response) or heart rate. Examples are Embrace, a Samsung-watch study and a convolutional-network detector.
- **NightWatch** pairs an optical heart-rate sensor (PPG) with an accelerometer on the upper arm. It alarms only when the wearer is lying down and either heart rate jumps or motion persists for 15 s.

In the table, sensitivity is the share of seizures detected, FAR is false alarms per 24 h, and latency is the delay from onset. Results are from hospital monitoring units unless marked otherwise.

| System | Sensors and logic | Sensitivity / FAR | Latency | Evidence level |
|---|---|---|---|---|
| Epi-Care Free ([Beniczky 2013](https://onlinelibrary.wiley.com/doi/10.1111/epi.12120)) | Wrist accelerometer; proprietary score with a fixed threshold | 89.7% (35/39) / 0.2 | 33 s after generalization | Phase 3 |
| Epi-Care at home ([Meritam 2018](https://pubmed.ncbi.nlm.nih.gov/29873828/)) | Same | Median 90% / 0.1 (reported by users) | — | Phase 4 |
| Embrace ([Onorati 2017 preprint](https://ecl.cc.gatech.edu/sites/default/files/publications/111959.pdf)) | Accelerometer + EDA, SVM on 10 s windows | 94.6% / 0.20 | Median 29 s | Multisite |
| Embrace, FDA trial ([Onorati 2021](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2021.724904/full)) | 40 accelerometer + EDA features, frozen | 96% / 0.83; zero during rest | Mean 37 s | Phase 3 |
| Embrace2, Active mode ([Jahani 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13075604/)) | Accelerometer + EDA | 16/16 when worn / 0.077; 20 of 29 false alarms from brushing | Median 25 s | Prospective |
| NightWatch ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)) | Upper-arm PPG + accelerometer; lying AND (heart-rate rule OR motion ≥15 s) | Median 86%; positive predictive value 49% | Not reported | Home, video-checked |
| SPEAC sEMG ([Halford 2017](https://pmc.ncbi.nlm.nih.gov/articles/PMC5698770)) | Biceps muscle activity (tonic phase) | 100% (29/29) when placed properly / 1.44 | Median 9 s | Phase 3 |
| CNN ensemble ([Spahr 2025](https://pmc.ncbi.nlm.nih.gov/articles/PMC12489714/)) | Accelerometer only, unfiltered magnitude, 30 s windows | 96% / 0.13 | Median 26 s | Independent multi-center test set |
| Kusmakar ([2019](https://pubmed.ncbi.nlm.nih.gov/29993501/)) | Wrist accelerometer, Poincaré-plot features, one-class classifier | 87% / 1.16 (GTCS only: 95% / 0.64) | — | EMU |
| Samsung watch ([Vakilna 2024](https://pubmed.ncbi.nlm.nih.gov/38738972/)) | Accelerometer + gyroscope + PPG, 68 features, random forest | 87% / 0.21 | — | Phase 2 |
| EpiWatch ([Neurology OA 2026](https://www.neurology.org/doi/10.1212/WN9.0000000000000111)) | Apple Watch app | 46/47; FAR about 1 per 12 days according to [press](https://www.news-medical.net/news/20260601/Apple-Watch-app-detects-seizures-with-9825-accuracy.aspx) | — | Phase 3, company-funded |
| Emfit bed sensor ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)) | 2–3 Hz clonic movement for 10–16 s | Median 21% | — | Comparator |
| 2026 meta-analysis ([Mohamed 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13350324/)) | Wrist-worn devices, pooled | 90.3% / 1.7 | — | 31 tonic-clonic studies |

The recurring features are:

- a movement-intensity gate (standard deviation or magnitude above about 0.05–0.2 g);
- rhythm measures such as zero-crossing rate, spectral band power and dominant frequency;
- nonlinear Poincaré-plot features;
- duration.

NightWatch's motion value is simply the number of zero crossings per axis per second ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)).

Most commercial algorithms are secret. Epi-Care's paper describes only "a predefined, generic convulsive seizure detection algorithm" with a fixed threshold ([Beniczky 2013 full text](https://static1.squarespace.com/static/574d96388259b5de673fe5d2/t/57ab00e9ff7c501b55d8c822/1470824681897/GTCS+detection.+Epilepsia+1-4%2C2013%2CEpi-Care-free.pdf)). The "2–3 Hz for 10–16 s" rule that is often attributed to it actually belongs to the Emfit bed sensor. In the same patients, that sensor detected a median of only 21% of seizures, against NightWatch's 85%.

The open-source OpenSeizureDetector (OSD) is fully documented. It works on the acceleration magnitude at 25 Hz in 5 s windows and runs an FFT. It alarms when 3–8 Hz power exceeds a threshold and also holds more than 57% of the power between 0.2 and 12 Hz. It escalates to an alarm after about 10–15 s of consecutive positive windows ([OSD source, community project](https://github.com/OpenSeizureDetector/Android_Pebble_SD/blob/master/app/src/main/java/uk/org/openseizuredetector/alg/SdAlgOsd.java); [defaults](https://github.com/OpenSeizureDetector/Android_Pebble_SD/blob/master/app/src/main/res/xml/sd_prefs_osd.xml); [persistence logic](https://github.com/OpenSeizureDetector/Android_Pebble_SD/blob/master/app/src/main/java/uk/org/openseizuredetector/alg/SeizureDetector.java)). It has no peer-reviewed performance data. Its FAQ concedes that some activities, brushing teeth among them, "will always give seizure detected alarms" ([OSD FAQ, community](https://openseizuredetector.github.io/pages-user/faq.html)).

Every motion-based system alarms well after the convulsion starts. Muscle-sensing sEMG is the exception at about 9 s. The reason is persistence, and persistence is the cheapest lever against false alarms. In the Melbourne pipeline, requiring 20 s of movement gave 2.43 false alarms a day. Cutting the requirement to 5 s raised that to 5.44 a day and lowered epileptic-seizure classification from 72.7% to 63.2% ([Naganur 2019](https://researchmgt.monash.edu/ws/portalfiles/portal/275443712/274499933_oa.pdf)). The operating threshold moves the false-alarm rate by orders of magnitude for a few points of sensitivity. Embrace's classifier gave 0.16 false alarms a day at 90% sensitivity but 5.9 a day at 100% ([Onorati 2017 preprint](https://ecl.cc.gatech.edu/sites/default/files/publications/111959.pdf)).

Against this backdrop, an alert about 4 s after shaking starts is not a strength. It is several times faster than any validated device because it confirms almost nothing. Users ask for alerts within about 30 s ([Hadady 2025](https://pmc.ncbi.nlm.nih.gov/articles/PMC12489716/)), so 15–25 s of the confirmation budget is going unused.

The ILAE-IFCN guideline comes from the International League Against Epilepsy and the International Federation of Clinical Neurophysiology. It found a high level of evidence for wearable detection of GTCS and FBTCS. It weakly recommends clinically validated devices for those seizures, especially for people who are often unsupervised, and does not recommend current devices for other seizure types ([Beniczky 2021 guideline](https://pubmed.ncbi.nlm.nih.gov/33678577/)). "Clinically validated" rests on a phase 0–4 framework modeled on drug trials. Phase 3 means a prospective, multicenter study with a predefined algorithm running in real time against video-EEG ([Beniczky and Ryvlin 2018](https://onlinelibrary.wiley.com/doi/10.1111/epi.14049)). Search summaries of the draft guideline mention about 90% sensitivity as the benchmark and at least 30 seizures from 20 patients for a phase 3 study ([ILAE proposed guideline, draft](https://www.ilae.org/download.cfm?downloadfile=37C7C8C0-B24C-11EA-9416204747814332&typename=dmFile&fieldname=filename)). The guideline separates alarms that summon help, which need "a very high sensitivity and very low false alarm rate", from tracking seizure counts, which can tolerate more false alarms ([ILAE guideline page](https://www.ilae.org/guidelines/guidelines-and-reports/proposed-clinical-practice-guideline-for-automated-seizure-detection-using-wearable-devices)). A student prototype tested on simulated movements sits at phase 0–1, and the one-page PDF should say so.

On false alarms, user tolerance is far lower than device performance:

- **Patients and caregivers** want detection near 100%. On average they accept about one false alarm per seizure, or one a week for someone who is seizure-free ([Van de Vel 2016](https://pubmed.ncbi.nlm.nih.gov/27454332/)).
- **Doctors** accept 90% detection with anywhere from 2 false alarms a week to 1 a month. The same authors recommend a target of 90% detection and one false alarm per seizure ([Van de Vel 2016](https://pubmed.ncbi.nlm.nih.gov/27454332/)).
- **A 2025 review** puts the acceptable range at **1–2 false alarms a week to 1–2 a month**, with latency expected under 30 s ([Hadady 2025](https://pmc.ncbi.nlm.nih.gov/articles/PMC12489716/)).

False alarms drive people away. Four of 71 home Epi-Care users quit over them ([Meritam 2018](https://pubmed.ncbi.nlm.nih.gov/29873828/)), and adolescents with frequent alarms began ignoring them ([Hadady 2025](https://pmc.ncbi.nlm.nih.gov/articles/PMC12489716/)). A 2026 review judged that "a single false alarm every 24 h would likely be impractical" ([Ho 2026](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2026.1756895/full)). Regulators were looser: Embrace's FDA trial required a lower 95% confidence bound on sensitivity above 0.7 and a false-alarm rate below 2 per 24 h ([Onorati 2021](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2021.724904/full)).

Reasonable targets for SynapSense, synthesized from these numbers rather than mandated anywhere, are:

- at least 90% detection of simulated tonic-clonic sequences;
- at most 1 false alarm per 24 h of daily wear, with 0.2 as a stretch goal;
- alert latency of 30 s or less from convulsion onset, and 60 s at worst.

A detector that alarms every time the wearer brushes with the sensor hand, twice a day, produces 14 false alarms a week. That is seven times the most lenient tolerance.

## The team's three ideas make good evidence but unsafe gates

| Idea | As a required condition | As supporting evidence | Main reasons |
|---|---|---|---|
| The clonic phase must follow a "silent" tonic phase | **No** | **Yes.** Shorten confirmation when a posture step-and-hold comes just before the rhythm | The tonic phase is a posture change, not silence. The full sequence appears in only 27% of GTCS. The FBTCS lead-in and jerks before the tonic phase make the preceding seconds busy. A quiet wrist is the default state, so "quiet before" says little |
| Orientation change or fall | **No** for both | **Yes for orientation:** the step is part of the tonic signature, and posture is useful context. **A fall becomes its own event** | Seizures in bed involve no fall. Wrist fall detection is unreliable. The direction of the tonic posture varies. Brushing changes orientation constantly |
| FFT targeting specific frequencies | Only a broad rhythm band (about 1.5–8 Hz), which the autocorrelation already provides | **Yes.** Track the dominant-frequency trend (slowing) and add a band-power ratio | Clonic jerks, brushing, clapping and scrubbing share 2–6 Hz. A narrow 2–3 Hz rule detected 21%. Slowing is the frequency feature with physiological backing |

### "Silent" readings before the clonic phase: reward them, never require them

The idea has a real basis. The tonic phase usually comes first, and the brief explicitly asks for "a sustained, evolving pattern consistent with tonic-to-clonic activity" ([Brief §5][brief]). It fails as a gate for three reasons:

1. **The tonic phase is not silent at the wrist.** It is a step in forearm orientation followed by a hold, sometimes with fine vibration. A literal "low motion before shaking" test would pass for almost any episode, because a still wrist is the normal state while sitting, reading or sleeping. Nothing stops a brushing session from starting after a quiet minute at a desk.
2. **A required tonic precursor would miss real seizures.** Only 27% of filmed GTCS showed every phase ([Theodore 1994](https://pubmed.ncbi.nlm.nih.gov/8058138/)), and some seizures have clonic jerks before the tonic phase. In FBTCS, the seconds before generalization contain fumbling and head turning. In one long-term care population, 57% of seizures were preceded by a myoclonic jerk ([Nijsen 2008 thesis](https://pure.tue.nl/ws/files/3111794/200811448.pdf)). Asymmetric posturing can leave the sensor wrist almost unchanged.
3. **The brief does not demand a visible tonic step.** It asks for a pattern "consistent with" tonic-to-clonic activity. A sustained rhythm that slows and is followed by stillness already meets that, with or without a tonic step.

The useful version is a precise, optional signature with three parts:

- an orientation step of roughly 30° or more;
- then at least 3–5 s of held orientation with low dynamic (gravity-removed) motion;
- with the hold ending within about 10–60 s before the rhythm starts.

When the signature is present it can shorten the confirmation time, and when it is absent nothing is lost. The cost is almost nothing. The current code already subtracts each window's per-axis mean to remove gravity (`src/motion_detector.cpp`), and that mean *is* the gravity direction. The angle between windows therefore costs one dot product and one arccos per second.

One caution comes from the brushing data. Lifting a toothbrush to the mouth is itself an orientation step, so the hold must be genuinely still for several seconds, and the brushing cues in the next section should cancel the bonus. No published wrist values support these thresholds.

### Orientation helps as context, but a required fall would miss the deadliest seizures

A fall should never be required. The highest-risk seizures start in bed, where there is nothing to fall from. Wrist fall detection is also weak on its own terms. A classic study concluded that "the wrist did not appear to be an applicable site for fall detection" ([Kangas 2008](https://doi.org/10.1016/j.gaitpost.2008.01.003)). Published algorithms averaged 0.57 sensitivity on real-world falls versus 0.91 on simulated ones ([Sensors 2018 review](https://pmc.ncbi.nlm.nih.gov/articles/PMC6068511/)), and no validated wrist seizure detector found uses a fall as an input. The brief agrees. Its seizure table says the fall from an atonic seizure "may be detectable, but the device cannot reliably identify the underlying cause". §5 asks the detector to "reject isolated impacts" ([Brief §3, §5][brief]). A fall therefore belongs in its own event type.

Orientation is more useful as context than as a trigger. The wrist's gravity vector shows how the forearm points, not whether the trunk is lying down. The tonic posture can go in any direction, so only "a step, then a hold" is meaningful, not any particular angle. Two contexts have measured value:

- **Rest.** Embrace produced zero false alarms during rest periods measured by its motion sensor, about 38% of recording time ([Onorati 2021](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2021.724904/full)). A wrist watch logged only 1 of its 204 non-seizure detections during sleep ([Lockman 2011](https://www.sciencedirect.com/science/article/abs/pii/S1525505011000229)). NightWatch goes further and alarms only when the wearer is lying down ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)). In children, over 90% of its false alarms came from the heart-rate branch, and restricting alarms to the horizontal position was the fix ([Leiden thesis, search summary](https://scholarlypublications.universiteitleiden.nl/access/item%3A3640072/view)).
- **A raised forearm, as in brushing.** A brushing-detection paper notes that earlier studies labeled a "raised hand state" ([mTeeth 2021](https://archive.md2k.org/images/papers/biomarkers/mTeeth-ACM-IMWUT-2021.pdf)).

Neither context has been tested with the way SynapSense sits on the wrist, and a tonic phase can also flex the arms. Both should adjust thresholds rather than block alerts.

### No frequency band separates brushing from clonic jerks, but frequency change does

Targeting specific frequencies cannot be the discriminator, because the confusing activities live in the same band as the seizure.

| Movement at the wrist | Typical rhythm | Source |
|---|---|---|
| Clonic jerks | About 5 Hz at onset, slowing below 1 Hz | [Nijsen 2008 thesis (textbook)](https://pure.tue.nl/ws/files/3111794/200811448.pdf) |
| Manual tooth brushing | About 4.3 Hz (230 ± 60 ms strokes); about 2 Hz in another study | [mTeeth 2021](https://archive.md2k.org/images/papers/biomarkers/mTeeth-ACM-IMWUT-2021.pdf); [smartwatch study, search summary](https://www.researchgate.net/publication/372968164_Precise_Toothbrushing_by_Wrist_Monitoring_Using_IMU_for_Better_Dental_Healthcare) |
| Clapping | 2.5–4.2 Hz | [Peltola, IEEE TASLP](https://www.researchgate.net/publication/3457767_Synthesis_of_Hand_Clapping_Sounds) |
| Running | Arm swing 1.3–1.9 Hz; step harmonics 2.6–3.8 Hz | [US patent 10900991, not peer-reviewed](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/10900991) |
| Walking | About 1 Hz | [medRxiv preprint 2023, not peer-reviewed](https://www.medrxiv.org/content/10.1101/2023.08.01.23293509v1.full.pdf) |

The only verified single-band detector in this literature is the Emfit bed sensor's 2–3 Hz rule, and it detected a median of 21% of seizures ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)).

Frequency analysis still has three jobs.

**1. Track how the dominant frequency changes over an episode.** This is the most valuable job. Clonic slowing is the one movement signature with physiological backing that voluntary movement cannot imitate. The Melbourne group used "evolving seizure frequency" to separate epileptic seizures from PNES, and noted that three tonic-dominant seizures without that evolution were misclassified ([Naganur 2019](https://researchmgt.monash.edu/ws/portalfiles/portal/275443712/274499933_oa.pdf)). Use the trend, not raw variability. From mTeeth's 230 ± 60 ms figure, brushing strokes vary by about 26% from stroke to stroke, so a stroke-by-stroke variability score would not separate the two. A steady downward slope in the block-by-block dominant frequency would.

**2. Add a band-power ratio in the style of OpenSeizureDetector.** The test requires most of the power between 0.5 and 12 Hz to be concentrated in roughly 2–8 Hz. It rejects broadband, non-rhythmic motion and the step harmonics of gait. In an anecdotal user report, widening OSD's band down to 2 Hz raised detection from 67% to 84% but caused more false alarms from slow walking ([OSD developer page, not peer-reviewed](https://openseizuredetector.github.io/pages-developer/flap-detector.html)). The ratio will not reject brushing, which is itself narrowband.

**3. Reach below 1.5 Hz once an episode is under way.** Otherwise the slowing tail disappears from the analysis.

The autocorrelation already estimates the period, and the current implementation is sound. It sums per-axis autocorrelations after removing each axis's mean, which is linear and unaffected by how the board is rotated. That is better than using the acceleration magnitude, which can double the apparent frequency. It is much better than the gyroscope magnitude, which rectifies the rotation and always doubles it. The weakness is coarse resolution at high frequency: lag 9 is 5.78 Hz and lag 10 is 5.20 Hz. Parabolic interpolation of the peak largely fixes this.

An FFT gives uniform 0.25 Hz resolution on a 4 s window, and cost is no obstacle. Arm's benchmark puts a 256-point floating-point real FFT at 14,285 cycles on a Cortex-M4. Six axes every second therefore take about 86,000 cycles, roughly 1.3 ms at 64 MHz or about 0.13% of the CPU ([Arm DSP white paper 2016](https://community.arm.com/cfs-file/__key/communityserver-blogs-components-weblogfiles/00-00-00-21-42/7563.ARM-white-paper-_2D00_-DSP-capabilities-of-Cortex_2D00_M4-and-Cortex_2D00_M7.pdf)). Buffers fit in about 10 KB of the 256 KB RAM. Either tool works. The constraint is validation data, not computation.

## Tooth brushing is the false alarm to beat, and duration alone will not beat it

### What the evidence says about brushing

Brushing is the best-documented false alarm for wrist seizure detectors, in old and new studies alike:

- **Epi-Care validation:** 6 of 40 false alarms came from two patients brushing with the sensor arm. The other 34 came from voluntary rhythmic arm movements such as card games and winding a cable ([Beniczky 2013](https://static1.squarespace.com/static/574d96388259b5de673fe5d2/t/57ab00e9ff7c501b55d8c822/1470824681897/GTCS+detection.+Epilepsia+1-4%2C2013%2CEpi-Care-free.pdf)).
- **Embrace2 (accelerometer plus EDA), newest EMU study:** **20 of 29 false alarms (69%) were tooth brushing**, although patients had been told to remove the device while brushing. One patient triggered three alarms despite daily reminders ([Jahani 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13075604/)).
- **A wrist-watch study:** 48% of non-seizure detections went uncancelled by patients who were awake and able to cancel. Brushing, applying cosmetics, rubbing hands and scratching were among the causes, and all but one false positive occurred while awake ([Velez 2016](https://www.sciencedirect.com/science/article/pii/S1059131116300255)).
- **The OpenSeizureDetector community** lists brushing hair or teeth with "no real solution available" ([OSD troubleshooting, community](https://openseizuredetector.github.io/pages-user/troubleshooting.html)).

Two lessons follow. Adding a second physiological sensor did not fix brushing for Embrace2, and neither did behavioral instructions. The fix has to be in the logic.

### Why the current score rewards brushing

Free-living wrist recordings from up to 30 people put a brushing stroke at **230 ± 60 ms**, about 4.3 Hz (roughly 3.4–5.9 Hz). The peak-to-valley amplitude on the dominant axis was 0.57 ± 0.35 g. That was measured at only 16 Hz, which underestimates peaks ([mTeeth 2021](https://archive.md2k.org/images/papers/biomarkers/mTeeth-ACM-IMWUT-2021.pdf)). The team's synthetic brushing model is its own guess, but its frequency matches: about 0.56 g RMS, 99% of variance on one axis, at 4.3 Hz.

Every part of the current score rewards this signal:

- the rhythm sits in the middle of the 1.5–6 Hz lag range;
- a clean back-and-forth stroke gives a high autocorrelation peak;
- the intensity ramp gives full credit at 0.95 g acceleration RMS and 145 °/s rotation RMS, so vigorous brushing earns the same intensity as the 3.5–5.4 g shake test.

The 3 s Candidate period covers about 13 strokes. A brushing episode lasts 92 s on average in mTeeth, and 155–207 s in other studies ([mTeeth 2021](https://archive.md2k.org/images/papers/biomarkers/mTeeth-ACM-IMWUT-2021.pdf)). A longer persistence requirement is still worth having, because it removes short bursts such as clapping, shaking hands dry and brief shakes. But brushing outlasts any persistence window a seizure detector can afford.

### Features that do separate brushing from clonic jerking

mTeeth also documents what makes brushing different. The brush stays on one tooth surface for "less than 5 seconds". It then moves on in transitions that are "rapid (lasting few hundred milliseconds) and frequent (tens of transitions in a brushing episode)", and the dominant axis and wrist orientation can change at each transition. Users also pause to spit. Clonic jerks, by contrast, slow down steadily and are followed by stillness, and the hand is not held at the mouth.

Two tempting shortcuts fail:

- **A "reject one-axis motion" rule.** It would also reject the team's own shake test (67–96% of variance on one axis), and no seizure data support it. What differs is how the dominant axis *switches over time*, not its share at any moment.
- **Raising the intensity ramp until brushing scores low.** That would help against brushing, but it could also silence real seizures. Wrist amplitude during a seizure has never been reported in a peer-reviewed paper and may be near 1 g RMS. The ramp's 0.2 g floor matches the 0.1–0.2 g activity gates in the literature ([Johansson 2019](https://research.chalmers.se/publication/508242/file/508242_Fulltext.pdf); [Naganur 2019](https://researchmgt.monash.edu/ws/portalfiles/portal/275443712/274499933_oa.pdf)) and should stay.

### What has been measured for reducing false alarms

| Technique | Measured effect | Caveat |
|---|---|---|
| Longer persistence | A 20 s versus 5 s minimum gave 2.43 versus 5.44 false alarms a day ([Naganur 2019](https://researchmgt.monash.edu/ws/portalfiles/portal/275443712/274499933_oa.pdf)) | Brushing lasts longer than any affordable window |
| Rest or sleep context | Zero Embrace false alarms during rest ([Onorati 2021](https://www.frontiersin.org/journals/neurology/articles/10.3389/fneur.2021.724904/full)). Nocturnal systems reached 0–0.03 per night, versus 0.20–1.92 per 24 h overall ([PubMed 37857030](https://pubmed.ncbi.nlm.nih.gov/37857030/)) | Stricter daytime rules cost daytime latency |
| Trained classifier plus a 10 s minimum event length | 2.25 fell to 0.15 false alarms per 24 h while sensitivity rose from 87% to 96% on the same 79 patients ([Dehigahawattage 2026, arXiv preprint, not peer-reviewed](https://arxiv.org/html/2610.05919v1)) | Needs large labeled data; the steps' effects were not separated |
| Extra physiological channel | Embrace (accelerometer plus EDA) reached about 0.2 per day, but brushing was still 69% of its false alarms ([Jahani 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13075604/)). Heart rate used as an OR-trigger caused over 90% of children's NightWatch false alarms ([search summary](https://www.researchgate.net/publication/361121090_Multimodal_nocturnal_seizure_detection_do_we_need_to_adapt_algorithms_for_children)) | Use only as AND-confirmation |
| User cancellation | 48% of non-seizure detections went uncancelled ([Velez 2016](https://www.sciencedirect.com/science/article/pii/S1059131116300255)) | A person having a seizure cannot cancel |
| Wear on the other wrist, or remove the device for brushing | Vendor advice ([Empatica](https://www.empatica.com/blog/how-the-alert-system-works-avoiding-false-alarms/); [Danish Care](https://danishcare.co.uk/epicare-blog/false-alarms)); the instruction failed in [Jahani 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13075604/) | Behavioral, and leaky |

No published study reports a brushing-specific rejector and its measured effect. Whatever the team builds will be new and must be validated on its own recordings.

### Recommended handling: delay the alert, don't drop it

This recommendation is a synthesis, not a published method. Flag an episode as **brushing-like** when at least two of these three cues appear during its first 15–20 s:

1. the forearm is raised (the axis along the forearm points well above horizontal);
2. the dominant axis or the orientation jumps several times within 15 s, with brief pauses;
3. the dominant frequency holds steady.

In a resting context, ignore the flag. In an active context, a flagged episode does not alert on duration alone. It alerts as soon as one of two things happens:

- clonic slowing appears;
- the rhythm stops, near-total stillness begins within a few seconds, and the stillness lasts 20–30 s.

After brushing, people rinse, spit and walk away. After a convulsion, about nine in ten lie still ([CURE summary](https://www.cureepilepsy.org/news/post-ictal-accelerometer-silence-as-a-marker-of-post-ictal-immobility/); [Kuo 2016](https://pmc.ncbi.nlm.nih.gov/articles/PMC4783192)). A rhythm that continues past 5 minutes alerts regardless, matching the emergency threshold in the brief's CDC reference ([CDC](https://www.cdc.gov/epilepsy/about/types-of-seizures.html)).

The design deliberately turns a potential false alarm into a later alert, not into silence, because users care more about sensitivity than about predictive value ([Hadady 2025](https://pmc.ncbi.nlm.nih.gov/articles/PMC12489716/)). A seizure wrongly flagged as brushing still produces an alert, about 20–30 s after the jerking stops. It is missed only if the person is agitated rather than still afterwards.

Two cheaper measures complement this:

- **Wear the device on the non-dominant wrist** (vendor advice; no clinical data compare the two sides).
- **Include running and clapping in the test set.** Running step harmonics at 2.6–3.8 Hz fall inside the current band.

A phone-triggered "brushing mute" that expires after 5 minutes would mirror OSD's manual mute. It is unstudied and risks missing a seizure during the mute, so if offered at all it should be an explicit, visible user choice.

## The brief already asks for a staged detector with evolving confirmation

The SynapSense brief calls itself a "concept design document" for an "educational prototype" that is "not a medical device" ([Brief][brief]).

**Goal and scope (§1).** The prototype "should prioritize convulsive (tonic–clonic) seizure detection, where wrist motion sensing has the strongest evidence base". GTCS and FBTCS are the primary target. "Selected focal motor or tonic events, if a person-specific pattern can be established" are secondary research targets. The brief states plainly that the device is "NOT a reliable stand-alone detector for every seizure type".

**Sensing (§2).** The accelerometer is the sensor for "repetitive shaking, impacts, falls, and changes in activity". The gyroscope helps "characterize rhythmic wrist rotation and distinguish some movements from simple translation". The microphone is optional context that "should not be a primary seizure trigger", because of privacy and because some seizures are quiet. An optional PPG "may provide supporting evidence of autonomic changes, but motion during a convulsion can corrupt optical readings". Skin temperature is "unlikely to be a useful primary trigger".

**Seizure table (§3).** GTCS is the "best initial target". FBTCS is a "good candidate once the bilateral convulsive phase begins", with no advance warning. Absence seizures are "poor", and atonic seizures are detectable only as a fall.

**Detection approach (§4).** Section 4 lays out a six-step "transparent, staged detector":

1. Sample at 25–100 Hz.
2. Remove bias, filter, compute acceleration and angular-rate magnitudes, and "identify missing or saturated samples".
3. Compute features on 2–5 s windows, such as "signal energy, peak-to-peak amplitude, variance, dominant frequency, periodicity, jerk, axis relationships, and duration".
4. Use "a candidate stage to flag unusually intense or rhythmic movement" and "a confirmation stage" that checks persistence and a "user-specific signature".
5. Apply context checks for "activity state, recent movement, device fit, sensor quality, and whether the wearer has acknowledged or cancelled a preliminary alert".
6. If confidence stays high "for a defined duration", timestamp the event, "save a short sensor-data window", and alert.

A TinyML classifier may come later, "after representative data are collected".

**False-alarm safeguards (§5).** The brief lists false triggers from "exercise, running, cycling, brushing teeth, vigorous hand movements, dropping the wrist, loose fit, or sensor artifacts". It offers seven safeguards that "can reduce—but not eliminate—false triggers":

- multi-feature confirmation;
- persistence and sequence: "look for a sustained, evolving pattern consistent with tonic-to-clonic activity; reject isolated impacts or brief ordinary movements";
- personal calibration;
- activity-aware logic that uses activities "as context rather than automatically suppressing all alerts";
- sensor-quality checks, with faults reported "separately from seizure alerts";
- a two-stage alert that must not "require cancellation to confirm an event when the wearer may be unable to respond";
- hysteresis and cooldown.

**Alerting (§6).** An on-device LED and a smartphone notification are required. The phone shows "event time, confidence, battery status, and instructions". The brief warns against automatic 911 calls.

**Rubric (§8).** IMU acquisition with a stored data window, the classifier, and BLE notifications get 20 points each. The one-page PDF on what the device detects gets 15, and efficient use of timers, GPIO and LEDs gets 10. Rubric item 5 grades detection of "the seizures you defined above", so the team sets its own scope.

The brief's five references point the same way:

- **CDC.** Tonic-clonic seizures cause "muscle stiffness and rhythmic jerking" and "usually last a few minutes", with confusion and tiredness afterwards. Call 911 after 5 minutes ([CDC](https://www.cdc.gov/epilepsy/about/types-of-seizures.html)).
- **Epilepsy Foundation** (seen through search summaries). Tonic-clonic seizures last 1–3 minutes, clonic jerking lasts "seconds to 1–2 minutes", and recovery takes "minutes to hours" ([Epilepsy Foundation, search summary](https://www.epilepsy.com/what-is-epilepsy/seizure-types/tonic-clonic-seizures)).
- **2025 ILAE classification.** It keeps focal-to-bilateral tonic-clonic seizures, replaces "awareness" with "consciousness" (the brief's wording), and describes a bilateral tonic-clonic seizure as "bilateral stiffening followed by bilateral 'shaking'" ([ILAE 2025 position paper](https://pmc.ncbi.nlm.nih.gov/articles/PMC12169392/)).
- **2026 AES, Epilepsy Foundation and Danny Did position statement.** Devices "perform best for tonic-clonic (convulsive) seizures" and should be judged on sensitivity, false-alarm rate and detection latency. False alarms cause alert fatigue but are lower during sleep. Devices fail, lose Bluetooth and get taken off. There is "insufficient data" that they prevent SUDEP ([AES position statement](https://cms.aesnet.org/about/about-aes/position-statements/noninvasive-seizure-detection-alerting-devices)).
- **2026 meta-analysis.** Across 31 tonic-clonic studies, pooled sensitivity is 89.9% with 1.43 false alarms per 24 h, and wrist devices reach **90.3% with 1.7 per 24 h**. Focal seizures reach only 73.5% sensitivity with 2.85 false alarms per 24 h. Results are not pooled by sensor type ([Mohamed 2026](https://pmc.ncbi.nlm.nih.gov/articles/PMC13350324/)).

Measured against that text, the current detector covers the candidate stage, dropout handling, separate fault reporting and hysteresis. The confirmation and context requirements are mostly open. The plan IDs refer to the final section.

| Brief requirement | Current detector | Gap | Plan item |
|---|---|---|---|
| §4.1 Sample at 25–100 Hz | 52 Hz, ±16 g, ±2000 °/s | None; 52 Hz covers the 2–8 Hz rhythm with margin | Keep |
| §4.2 Bias, filtering, missing or saturated samples | Window means removed; windows with gaps or stale data rejected; clipped samples kept | Clipping neither counted nor reported | A3 |
| §4.3 Features including dominant frequency, jerk, axis relationships, duration | Energy (RMS) and periodicity (autocorrelation) | No frequency trend, duration, axis-switching or orientation features | B1, B4, B5 |
| §4.4 Candidate and confirmation stages | Candidate at score ≥70; confirmation lasts 3 s | Confirmation too short; no user signature | A2, B3–B6, A1 |
| §4.5 Context: activity, recent movement, fit, quality, cancel | Sensor faults reported separately | No activity or rest state, fit check or cancel path | B2, A3, A4 |
| §4.6 Defined duration, timestamp, saved data window | Alert after 3 s | Duration too short; confirm the recorder keeps a window from before and after the event | A2, A5 |
| §5 Multi-feature confirmation | Two features | Add sequence and context features | B3–B5, C1 |
| §5 Persistence and sequence | Nothing beyond 3 s | The core gap | A2, B3, B4, B6 |
| §5 Personal calibration | None | Needs recordings of each wearer | A1, C6 |
| §5 Activity-aware logic | None | Rest and active modes, brushing flag | B2, B5 |
| §5 Sensor-quality checks | Faults and dropouts | Clipping, battery, removal, loose fit | A3 |
| §5 Two-stage alert | None | LED pre-alert, phone cancel, automatic escalation | A4 |
| §5 Hysteresis and cooldown | Trigger at 70, reset at ≤35 for 10 s, one alert per episode | Already met; add status updates that do not re-alert | A5 |
| §6 LED plus phone message with time, confidence, battery, instructions | Not specified in the detector description | Add confidence, evidence flags and battery to the event packet | A5 |

## Realistic scope is one strong seizure target plus honest side events

Only tonic-clonic seizures have guideline-level evidence for wrist detection. Everything else is either a person-specific experiment or out of reach of a wrist IMU. The table lists each seizure type or related event and what the hardware can do with it.

| Seizure or event | Wrist IMU alone | With optional sensors | Evidence | Tier |
|---|---|---|---|---|
| GTCS, convulsive phase | Yes | PPG or EDA as confirmation after the event | About 90% sensitivity at 0.1–1.7 false alarms per 24 h; supported by the guideline | **Core** |
| FBTCS, bilateral phase | Yes once bilateral; no warning during the focal lead-in | Same | Same as GTCS (brief §3) | **Core** |
| Prolonged convulsion (over 5 min) | Yes, from rhythm duration | — | CDC emergency threshold | **Core escalation** |
| Postictal immobility | Yes, as confirmation or status | PPG (heart rate still high); EDA rose in 73% of convulsive seizures ([Onorati 2017](https://ecl.cc.gatech.edu/sites/default/files/publications/111959.pdf)) | Indirect; a wrist "silence" measure matched immobility in one study (summary only) | **Core enhancement** |
| Tonic seizure involving the arm | Possibly | PPG heart-rate rise | A wrist accelerometer + gyroscope network detected 10/10 test seizures in 3 patients, with 0.16 false alarms per night and 14 s mean latency ([Larsen 2024](https://pubmed.ncbi.nlm.nih.gov/39076045/)) | Stretch (the brief's secondary target) |
| Focal clonic seizure in the sensor arm | Possibly, tuned to the person | — | Focal motor seizures without spread: 75% sensitivity at 13.4 false alarms per 24 h ([Böttcher 2022, search summary](https://www.eti.uni-siegen.de/ubicomp/papers/ubi_sensors2022.pdf)) | Stretch |
| Hypermotor seizure | Partly; would need a non-rhythmic branch | Heart rate | Validated only with an upper-arm heart-rate plus accelerometer device at night ([Arends 2018](https://pmc.ncbi.nlm.nih.gov/articles/PMC6260200)) | Research |
| Myoclonic clusters | Possibly, by counting spikes | PPG | NightWatch counts clusters; no wrist figures | Research |
| Isolated myoclonic jerk | No | — | Detector false positives were sharp normal movements ([Nijsen 2010](https://doi.org/10.1109/TITB.2010.2058123)) | Out of scope |
| Atonic seizure | Only the fall | — | The cause cannot be identified from an impact (brief §3) | Fall event only |
| Epileptic spasms | Uncertain; mostly in infants | — | No wrist evidence | Out of scope |
| Focal seizure with impaired consciousness and automatisms | Limited | PPG (heart rate changes in about 71% of focal seizures) ([Eggleston 2014, search summary](https://stanfordhealthcare.org/publications/326/326814.html)) | No wrist validation | Out of scope |
| Focal non-motor seizure, absence seizure | No | Needs EEG | Brief: "poor"; ILAE: not recommended | Out of scope |
| Fall or impact | Best effort | — | Real-world sensitivity about 0.57 | Separate event |
| Device removed or loose | Heuristic only | Temperature (weak), PPG contact | Unvalidated | Fault event (brief §5) |
| Clipping, data dropouts | Yes, deterministic | — | — | Fault event (brief §5) |
| Low battery | Yes, via the ADC | — | — | Fault and status (brief §5, §6) |
| Lost Bluetooth link | Store events and resend on reconnect | — | The AES statement lists Bluetooth loss as a failure mode | Status |

### Microphone

The brief's demotion of the microphone matches the evidence:

- A bedside audio-video system detected 15 of 16 major convulsive seizures ([Nelli, search summary](https://pmc.ncbi.nlm.nih.gov/articles/PMC9480955)).
- A commercial acoustic monitor caught only 11% of tonic-clonic seizures ([audio feasibility study, search summary](https://pmc.ncbi.nlm.nih.gov/articles/PMC7269794)).
- A neck-worn acoustic sensor reached 88% sensitivity but with 0.83 false positives per hour, about 20 a day ([Imperial College, search summary](https://spiral.imperial.ac.uk/bitstream/10044/1/94524/7/Assessing_the_Feasibility_of_Acoustic_Based_Seizure_Detection.pdf)).
- No study of a wrist-worn microphone was found.

The on-board PDM microphone draws about 670 µA in standard mode, versus 1 µA asleep, and powers up in about 6 ms ([microphone datasheet](https://files.seeedstudio.com/wiki/XIAO-BLE/mic-MSM261D3526H1CPM-ENG.pdf)). That is close to the 0.90 mA the whole IMU draws with both sensors in high-performance mode ([LSM6DS3TR-C datasheet](https://www.st.com/resource/en/datasheet/lsm6ds3tr-c.pdf)). If used at all, the microphone should be powered for a few seconds only after an IMU candidate. It should compute loudness or rhythm on the device, store no raw audio, and only ever add confidence, never veto an alert.

### PPG, EDA and temperature

Heart rate helps more. Heart rate rises during seizures in about 82% of patients ([Eggleston 2014, search summary](https://stanfordhealthcare.org/publications/326/326814.html)). On a Samsung watch, heart-rate features outperformed accelerometer and gyroscope features ([Vakilna 2024](https://pubmed.ncbi.nlm.nih.gov/38738972/)). But convulsive motion corrupts optical readings, and NightWatch's heart-rate branch caused most children's false alarms when it could trigger an alarm on its own. PPG therefore belongs as an AND-confirmation after the motion stops: is heart rate still well above the wearer's baseline? Adding it needs a skin-facing optical window and LED current on a small battery, in a case already tight around a 20 × 20 × 5 mm LiPo.

EDA needs skin electrodes and an analog front end. It did not stop brushing alarms for Embrace2. Skin temperature has no detection evidence, and at most it is a weak hint about whether the device is on the wrist.

### Fault and device events

Fault and device events are cheap and required:

- **Interrupts.** The LSM6DS3TR-C provides hardware free-fall, wake-up, 6D-orientation and activity/inactivity interrupts, plus a 4 KB FIFO ([datasheet](https://www.st.com/resource/en/datasheet/lsm6ds3tr-c.pdf)).
- **Falls.** OSD's open-source wrist fall rule is a reasonable starting point: within 1.5 s, the magnitude drops below 0.5 g and then exceeds 3 g. It ships disabled by default ([OSD fall code, community](https://github.com/OpenSeizureDetector/Android_Pebble_SD/blob/master/app/src/main/java/uk/org/openseizuredetector/alg/SdAlgFall.java)).
- **Removal.** Off-wrist stillness tends to be unusually noise-free, with gravity aligned to a device axis, as when the board lies flat on a table. Stillness within several minutes after a convulsive episode must always be treated as postictal, never as "device removed".

### What the one-page PDF should say

The one-page PDF (15 rubric points) should cover:

- what the device detects: sustained, rhythmic convulsive arm movement typical of the convulsive phase of GTCS and FBTCS;
- what it cannot do: warn during a focal lead-in, or detect absence, non-motor, isolated myoclonic or atonic seizures as such;
- that falls and device faults are reported separately;
- that brushing teeth and other rhythmic activities can trigger it, and on which wrist to wear it;
- that it has been tested only on simulated movements (phase 0–1);
- that it is not a medical device and makes no claim to prevent SUDEP, in line with the AES statement.

## A prioritized plan, with each change's price

Each change below is mapped to the brief section it satisfies.

- **Latency** is the change in alert delay compared with today's alert, which comes about 4 s after shaking starts.
- **Sensitivity risk** is the risk of missing or delaying real seizures.
- **Compute** assumes the 64 MHz Cortex-M4F.

Group A is cheap and mostly required by the brief. Group B is the core strengthening. Group C is optional.

| ID | Change | Brief § | Latency | Sensitivity risk | Compute / RAM | Data needed to validate |
|---|---|---|---|---|---|---|
| **A1** | Build the test set and harness first. Extend `tools/synth_imu.py` to generate tonic step → slowing clonic phase → stillness. Script human simulations, record brushing and daily life, replay everything through the host tests, and report false alarms per 24 h, latency and detection rate | §5 personal calibration; §8 item 5 | None | None | Host only | At least 20 scripted simulations per person; 30–60 brushing sessions on the sensor wrist; about 72 h of daily wear; 3+ nights; WISDM, UCI-ADL and mORAL brushing data |
| **A2** | Persistence: alert after 20 Candidate-seconds within a 25 s window, tolerating gaps; 10 s when B2 or B3 evidence is present | §4.4, §4.6, §5 persistence | +7 to +17 s (alert about 11–21 s after rhythm onset, about 25–40 s after convulsion onset) | Low: the shortest convulsion in Kuo was 16 s; only very short ones are lost | A counter; negligible | Brushing, clapping and hand-drying recordings to measure the change in false alarms |
| **A3** | Quality events: count clipped samples per window, report battery voltage over BLE, add an off-wrist heuristic, count dropouts; give each its own BLE event type | §4.2, §4.5, §5 quality, §6 battery | None | Low, provided stillness after a convulsion is never labeled "removed" | Negligible | Recordings of the board still on a desk versus still on a wrist; overnight wear |
| **A4** | Two-stage alert: LED pre-alert, 10–15 s cancel window through a BLE write from the phone, automatic send if not cancelled, no waiting when confidence is high. Do not use an IMU double-tap as the cancel gesture, because clonic jerks could trigger it | §5 two-stage; §4.5; §6 | 0 to +15 s | None, because silence means the alert is sent | Negligible | A usability check only |
| **A5** | Event packet with event ID, onset time, confidence, evidence flags, battery and clip fraction. Status updates (ended, still, longer than 5 min) reuse the same ID instead of re-alerting | §4.6; §5 hysteresis; §6 | None | None | A few bytes | None |
| **B1** | Per-second feature ring covering 60–120 s: RMS, autocorrelation peak with interpolated period, gravity vector, dominant axis, clip count | §4.3 | None | None | About 1–6 KB RAM | — |
| **B2** | Rest or active context from the last 15–30 min of activity. At rest, confirmation drops to 10 s and the brushing flag is ignored | §4.5 activity; §5 activity-aware | −10 s at rest | Daytime seizures keep the 20 s rule; a wrongly detected rest state raises false alarms | Negligible | Several nights and days of wear |
| **B3** | Tonic-precursor bonus: orientation step of about 30° or more plus a 3–5 s hold before the rhythm | §5 sequence | −5 to −10 s when present | None (bonus only) | One dot product and one arccos per second | Scripted simulations; how often daily activities earn the bonus by mistake |
| **B4** | Clonic-slowing evidence: dominant-frequency trend across the episode; extend lags down to about 0.75 Hz on an 8 s buffer, only while in Candidate or Alert | §4.3 dominant frequency; §5 sequence | None as a bonus; needs 10–20 s of rhythm before it counts | Low as a bonus. Moderate where B5 requires it (tonic-dominant seizures, a wrist that stops jerking early) | About 2–4 ms/s while active; about 5 KB buffer | Synthetic slowing. Real clonic frequency trajectories at the wrist exist only through a clinical partner |
| **B5** | Brushing-like flag (raised forearm, axis and orientation switching, steady frequency). In an active context, alert only on slowing, postictal stillness, or rhythm longer than 5 min | §5 multi-feature, activity-aware | For flagged episodes, the alert moves to about 20–30 s after the jerking stops (about 1.5 min after onset) | Moderate: a wrongly flagged seizure alerts late, and is missed only if the person is agitated afterwards | Negligible | The heaviest need: manual and electric brushing with both hands, hair brushing, scrubbing; simulations to measure how often seizures are wrongly flagged |
| **B6** | Postictal stillness check: stillness starts within about 5 s of the rhythm ending and lasts at least 20–30 s. It raises confidence, sends a status update and provides the late-alert path | §5 sequence; §4.6 | None on the main path | None (an extra path) | Negligible; the LSM6 inactivity interrupt is optional | Behavior after brushing and after exercise; sitting still |
| **C1** | FFT features: Hann-windowed 256-point FFT per axis with the spectra summed; band-ratio gate; trigger floor of about 2 Hz while tracking down to 0.75 Hz; upper edge at 8 Hz | §4.3 | None | Low to moderate (from raising the trigger floor) | About 1.3 ms/s, about 10 KB | Walking, running and cycling |
| **C2** | Fall/impact event: free fall below 0.5 g, impact above 3 g within 1.5 s, then orientation change and stillness | §2; §3 atonic row; §5 isolated impacts | Separate event | Separate event | Free-fall interrupt | Drops onto a mattress, wrist slams, sitting down hard |
| **C3** | Experimental tonic-seizure branch for one specific person | §1 secondary targets | — | High false-alarm risk | Small | Not available; demo only |
| **C4** | Microphone after a candidate: loudness and rhythm only, no raw audio | §2 microphone | None | None, provided it never vetoes | About 0.67 mA only while on | Room recordings |
| **C5** | PPG confirmation after the motion stops | §2 optional sensors | Adds a window after the event | None if used only as AND after the alert | I2C, LED current, enclosure space | Resting and post-exercise heart rate |
| **C6** | TinyML classifier | §4 preamble | Varies | Varies | Spahr's CNN ensemble took about 1.1 s per window on a smartwatch processor; too large for this MCU as is | Hundreds of labeled hours, including real seizures |

### The resulting decision logic

The plan keeps today's Monitoring → Candidate → Alert → Cooldown machine and its 70/35 hysteresis. What changes is what happens between Candidate and Alert:

1. **Default:** the Candidate stage must accumulate 20 Candidate-seconds within 25 s.
2. **Faster when evidence supports it:** the requirement drops to 10 when the wrist was at rest beforehand, when a tonic posture step-and-hold preceded the rhythm, or when slowing is already visible.
3. **Deferred for brushing-like episodes:** in an active context, a brushing-like episode waits for slowing, for postictal stillness, or for 5 minutes of rhythm.
4. **Pre-alert:** confirmation lights the LED and sends a pending notice. It escalates automatically after 10–15 s unless the phone cancels it, and it skips the wait when confidence is high.
5. **After the rhythm stops:** the detector checks for stillness, sends status updates under the same event ID, and never labels that stillness as "device removed".

Measured from the start of the tonic phase, the default path alerts at roughly 25–40 s, in line with Embrace and Epi-Care. The brushing-deferred path alerts at roughly 1.5 minutes.

### Validation

Validation has to be honest about what the data can show.

**Synthetic positives** should follow the medical numbers in the first section:

- tonic phases of 4–60 s, absent in about a quarter of cases;
- clonic phases of 15–90 s, slowing from about 5 Hz to under 1 Hz with exponentially growing gaps;
- wrist amplitudes spanning 0.3–3 g RMS;
- a truncated slow tail in roughly a third of cases (about 59% of FBTCS end asynchronously, and a randomly placed sensor is on the side that stops first about half the time);
- stillness afterwards in about nine in ten.

**Human simulations** test real sensor behavior, but actors cannot reproduce the exponential gaps ([Conradsen 2013](https://pubmed.ncbi.nlm.nih.gov/22999391/)). Report the result as "detection rate on simulated episodes", never as clinical sensitivity.

**For negatives,** zero alarms in 30 brushing sessions bounds the per-session alarm probability at about 10% with 95% confidence (the statistical "rule of three"). Supporting "at most 1 false alarm per day" needs about 72 h of wear with no false alarms.

**Public data** helps with the negatives. WISDM has 51 people brushing teeth for 3 minutes each, with a watch accelerometer and gyroscope at 20 Hz ([UCI 507](https://archive.ics.uci.edu/dataset/507/wisdm+smartphone+and+smartwatch+activity+and+biometrics+data)). UCI-ADL has wrist brushing data ([UCI 283](https://archive.ics.uci.edu/dataset/283/dataset+for+adl+recognition+with+wrist+worn+accelerometer)). mORAL has 197 free-living brushing episodes from both wrists at 16 Hz ([MD2K](https://mhealth.md2k.org/resources/datasets.html#mORAL)). All of these need resampling to 52 Hz on the host. For positives, the UEA "Epilepsy" set offers only healthy actors imitating seizures at 16 Hz ([UEA archive](https://arxiv.org/pdf/1811.00075)). The public SeizeIT2 release contains only focal epilepsy and is not wrist-worn ([SeizeIT2](https://arxiv.org/abs/2502.01224v1)). No public wrist recording of real GTCS was found, so a true sensitivity figure would require a clinical partner.

### Suggested order of work

1. **First:** A1–A5. They are cheap, the brief requires most of them, and A1 is needed to measure everything else.
2. **Next:** B1–B3 and B6.
3. **Then:** B4 and B5, once brushing recordings exist to tune them.
4. **If time allows:** the C items.

For rubric item 7, using the IMU's FIFO and its activity and free-fall interrupts, and running the extended autocorrelation only during Candidate, are the class-relevant ways to keep the new features cheap in power.

## Conclusion

The research changes the question from "which extra gate should the detector require?" to "what evidence earns an alert, and how fast?" All three of the team's ideas fail as gates for the same reason: they encode the textbook seizure, and only about a quarter of filmed seizures follow the textbook. They succeed as evidence because each one, when present, is hard for daily life to produce. The single most informative cue, clonic slowing, plays out over tens of seconds and is followed by a minute of stillness. That means the detector's unit of analysis has to grow from a 4 s window to a 30–120 s episode with memory of what came before and after. That is the architectural change behind every item in the plan, and it costs kilobytes and microseconds, not a new sensor. The Embrace2 result makes the same point from the other side: a commercial device with a second physiological channel still lost 69% of its false alarms to brushing, so better logic, not more hardware, is what fixes this problem.

The uncomfortable finding is about testing, not detection. The team's only positive example, vigorous hand shaking at a steady 4–6 Hz, matches the literature's description of a false alarm almost exactly: voluntary, constant frequency, no tonic step, no slowing, no stillness afterwards. Each change that makes SynapSense more seizure-specific will make it worse at detecting that test. The team should therefore retire the shake test as proof of detection and keep it only as a check that the plain "sustained vigorous rhythm" path still works. If the team can show on its own recordings that a slowing-or-stillness requirement removes brushing alarms without losing realistic simulated seizures, it will have built and checked a feature that a 2018 review said no movement sensor yet used. That is a credible contribution, provided it is presented honestly as phase 0 evidence.

[brief]: <../../SynapSense_Seizure_Detection_Project_Description%20(1).pdf>
