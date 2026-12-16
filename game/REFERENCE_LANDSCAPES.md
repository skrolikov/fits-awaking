# Landscape reference pass

Source art remains in `../Concept - Arts/Arts/` and is not modified by engine work.

The foreground in `Утро.png` and `Утро2.png` has fractured rock silhouettes, damp soil and small vegetation. `Тихая долина на закате.png` depends on an articulated foreground, forest depth, mountain layers and soft atmospheric separation. `Пейзаж с пустыней и лесом.png` adds cliffs and transitions between exposed rock, sand and forest. Increasing texture contrast alone cannot supply these shapes.

This pass adds actual protruding rock geometry, compound outcrops, faceted mountain mesorelief, more sky fill on shadowed surfaces and stronger distance haze. Placement uses geology and ground shape; it does not use one global altitude cutoff to decide where rock or grass appears. Mountain displacement has a smooth altitude envelope and cave guards, which are geometry controls rather than a material classification.

Press `Home` for the ground overlook. F2 remains the 300 m overview. Run `out/release/bin/fits.exe --reference-preview --validation` for fixed-camera diagnostic captures. The comparison with rocks hidden isolates decorative geometry; both images already contain the updated mountain displacement and lighting, so this is not a complete before/after comparison of the entire engine.

The generated rocks still have convex pieces and limited prototype variation. Close views expose simplified intersections, lighting and ground contacts. They have no collision, density, digging, drainage or persistence integration. Mountain detail is a static displacement field rather than layered cliff geology. See [Terrain surfaces](TERRAIN_SURFACES.md) and [World generation](WORLD_GENERATION.md) for bounds and guard regions.

The reference gap remains substantial: foliage silhouettes and antialiasing, ground plant variety, stratified cliff faces, local contact shadows, volumetric cloud structure and distant forest composition need further work. Close ground rendering also remains too expensive on the tested integrated GPU. The diagnostic report in `out/reference-review.html` includes actual engine captures and measured limitations rather than a generated target image.
