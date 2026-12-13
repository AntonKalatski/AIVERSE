# Arbor crown architecture at three ages

Native implementation and test stage `5ba22a84ce3180ace6e37a70211b5b46862f9715` is based on `925dcb0b3`. The presets share the deterministic integer generator. The comparison below uses growth ages 15, 55 and 100 ticks with maturity at 100 and seed 2718 throughout. These ticks express relative maturity. The intermediate stage used by the demo exporter receives the new crown morphology through its existing treeProfileAtAge call.

![Ten native woody crowns at three growth stages](../evidence/macro-sand-grass-20261202/arbor-crowns-three-ages.png)

## Reference review

Species names in the catalog are generic. These references describe the representative growth habit chosen for each preset. Height ratios, branch counts and artistic blend coefficients are authoring choices.

| Preset | Reference trait and implementation |
| --- | --- |
| Spruce | Norway spruce retains a cone-shaped crown. The existing whorled, tapered crown represents this form. [Forestry England](https://www.forestryengland.uk/tree-species/norway-spruce) |
| Pine | Scots pine loses low limbs as its young conical crown develops a rounder upper outline. Crown lift, widening and roundness now develop continuously. [Forestry England](https://www.forestryengland.uk/tree-species/scots-pine) |
| Fir | European silver fir has whorled limbs with modest upward pitch. The fir profile retains its straight leader and nearly horizontal tiers. [Oregon State](https://landscapeplants.oregonstate.edu/plants/abies-alba) |
| Larch | European larch combines a pyramidal outline with drooping branches. Its whorls now slope gently down. [Oregon State](https://landscapeplants.oregonstate.edu/plants/larix-decidua) |
| Oak | English oak carries sturdy scaffolds in a spreading crown. The existing broad envelope and stout scaffold dimensions fit this trait. [Woodland Trust](https://www.woodlandtrust.org.uk/trees-woods-and-wildlife/british-trees/a-z-of-british-trees/english-oak/) |
| Birch | Silver birch progresses from a pyramidal to a rounder outline with pendulous twigs. Its young envelope now tapers and the smallest woody order hangs from ascending scaffolds. [Oregon State](https://landscapeplants.oregonstate.edu/plants/betula-pendula) |
| Maple | Norway maple has a broad crown on stout stems. The recipe retains its rounded primary envelope. [Oregon State](https://landscapeplants.oregonstate.edu/plants/acer-platanoides) |
| Apple | Crab apple has an irregular, spreading crown. The existing low scaffolds, broad reach and varied branch bearings represent this habit. [Woodland Trust](https://www.woodlandtrust.org.uk/trees-woods-and-wildlife/british-trees/a-z-of-british-trees/crab-apple/) |
| Willow | The weeping willow has hanging branches and stems. The terminal order now descends more steeply, while the thick axes arch above it. [NC State](https://plants.ces.ncsu.edu/plants/salix-babylonica/) |
| Poplar | The columnar preset represents Lombardy poplar, a narrow form with much greater height than spread. The existing narrow crown remains appropriate. [Oregon State](https://landscapeplants.oregonstate.edu/plants/populus-nigra-italica) |

## Verification

Native tree_lifecycle and arbor standalone suites compiled with clang++ -std=c++20 -O1 and ran on macOS with assertions enabled. The lifecycle regression covers 30 specimens, branch ancestry, deterministic replay, height and branch-count progression. The tests check juvenile and mature Scots pine distributions directly on actual endpoints, the upward first-order and downward third-order branches of birch and willow, and descending larch limbs. The optional Box3D test belongs to the project gate.

The image projects the native curved woody axes at eight segments per branch with a consistent scale within each species. Native CSV data and binaries are in `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-architecture`. The first pine limbs began at 22%, 26% and 50% of height. In mature silver birch, 24/24 scaffolds rose and 119/144 terminal curves descended. For weeping willow these counts were 22/22 and 132/132.

The combined asset bake must regenerate pine, larch, birch and willow after merging the companion shoot-layout changes. The integration owner runs final scene verification and the merged-tree Mac quick gate.
