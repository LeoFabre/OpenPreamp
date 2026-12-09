# Piste : alimentation externe (plus de 230 V dans le boîtier)

**Date** : 2026-10-23
**Statut** : ✅ **DÉCIDÉE le 2026-10-23 (Leo), dès le premier préampli — option B** : Mean Well GST60A12-P1J
(Amazon) + SD-50A-5 + embase Switchcraft L722ASH (Mouser), sans fusible d'entrée (protections du bloc, du SD-50A-5, F1 et F301). Câblage et check-list :
`../../../hardware/main_module/CE_CHECKLIST.md`, `../../../hardware/main_module/GUIDE_FABRICATION.md`.

## Pourquoi

Vendre un appareil avec du 230 V dedans fait de Leo le fabricant d'un appareil secteur : sécurité électrique
(directive basse tension) à démontrer, embase, terre, fusible, cache-bornes, et la responsabilité d'un choc ou d'un
incendie. En kit, c'est pire : l'acheteur câble lui-même le secteur. Un **bloc secteur externe déjà certifié CE**
(classe II, comme un chargeur de portable) porte tout le 230 V : le boîtier ne contient plus que de la très basse
tension. Ce qui reste à démontrer est surtout la CEM. Les kits redeviennent possibles.

## Ce qui ne change PAS : la carte mère

**Aucune modification de PCB n'est nécessaire.** La mère attend déjà du 5 V sur J1 (bornier, F1 5 A, D2 SMAJ5.0A,
C4 1000 µF) et du 12 V sur J5 (câble CAN, F301, D302 SMAJ15A). Peu lui importe d'où viennent ces tensions. Les
cartes filles ne voient que la mère.

## Ce qui change : ce qu'on met dans le boîtier

### Option A — un bloc 5 V externe (le plus simple)

- Bloc de table **5 V, ≥ 6 A** (type Mean Well GST60A05, 5 V 6 A), fiche **4 broches DIN** ou jack 2,5 mm prévu
  pour ce courant ; embase panneau assortie au dos du boîtier ; deux paires vers J1 et vers le Bela, comme
  aujourd'hui.
- Budget : LED plafonnées à 4,5 A par le firmware + mère ≈ 0,3 A + Bela ≈ 0,3 A ≈ 5,1 A : **6 A tient, sans
  marge pour les modules enfants**.
- **Pas de 12 V** : J5 reste vide, donc pas de modules enfants alimentés par le câble CAN — ou un convertisseur
  5 → 12 V en plus, ce qui mange la marge du bloc.

### Option B — un bloc 12 V externe + un convertisseur 12 → 5 V interne (recommandée si vente)

- Bloc de table **12 V, 5 A (60 W)** (Mean Well GST60A12-P1J, fiche 5,5 × 2,1) : ≈ 30 W pour le préampli + ≈ 9 W pour les modules enfants prévus (spec CEM §5). Le GST90A12 (80 W, DIN 4 broches) reste possible si les modules en demandent plus.
- 12 V → **J5 directement** : le câble CAN est alimenté, les modules enfants marchent.
- 12 V → **convertisseur DC/DC 12 → 5 V, ≥ 8 A** (module certifié, type Mean Well DDR-60 / RSD, pas un module
  AliExpress : c'est lui qui portera la CEM) → J1 et Bela.
- Une protection d'entrée côté 12 V (fusible, inversion de polarité) avant le convertisseur.
- Plus tard, le convertisseur peut être intégré à une **révision** de la mère ; ce n'est pas nécessaire pour
  démarrer.

## Ce qui change dans la check-list CE et le câblage

- Disparaissent : embase IEC filtrée, fusible secteur, terre au châssis par cosse, cache-bornes 230 V, essais
  diélectriques. Le conduit secteur (EN 55032) est porté par le bloc.
- **La référence du châssis change** : sans terre, le châssis (tôle, boîtier) se relie au **0 V** en un point
  (aujourd'hui H1–H4 de la mère, à vérifier). L'appareil devient « flottant » comme la plupart des appareils audio
  sur bloc externe ; à surveiller sur les boucles de masse audio et l'ESD (EN 61000-4-2 garde son chemin par la
  tôle).
- Reste à démontrer : CEM rayonnée et conduite côté DC, ESD, et l'audio (le hachage des LED à 4,5 kHz passe
  maintenant par un câble externe plus long : le garder court, ferrite possible).

## Conséquence sur la future carte d'E/S symétriques

`hardware/audio_out/NOTES.md` prévoit un **±15 V linéaire à partir d'un transformateur torique 2 × 15 V** — donc
du 230 V. Avec une alim externe, le ±15 V doit venir d'un **convertisseur DC/DC isolé 12 → ±15 V** (plus bruyant,
à filtrer : LC + LDO), ou d'un bloc externe dédié. **À trancher avant de dessiner la carte d'E/S**, pas après.

## Coût indicatif (à relever)

Option B : bloc 12 V 90 W ≈ 30–40 €, DC/DC 12 → 5 V 60 W certifié ≈ 20–30 €, embase DIN 4 broches ≈ 5 €, contre
alim interne ≈ 15 € + embase IEC filtrée ≈ 25 € + accessoires secteur. Ordre de grandeur comparable ; le gain est la
conformité et la responsabilité, pas le prix.
