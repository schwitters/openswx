# libopenswfeat

Reads the feature tree of SolidWorks parts, and the patterns, cuts and holes of assemblies. It needs `libopenswx` only.

```cpp
#include "openswfeat/feature_tree.h"

const auto inspection = openswx::InspectContainer(path);
if (!inspection.ok()) return;
const auto tree = openswfeat::ReadFeatureTree(inspection.value());
if (!tree.ok()) return;
for (const auto& configuration : tree.value().configurations)
  if (configuration.features)
    for (const auto& feature : *configuration.features)
      std::cout << feature.name << ' ' << feature.class_name << '\n';
```

`swx_features PART.SLDPRT...` prints the same as tab-separated text. Options add
more:

| Option | Environment variable | Prints |
| --- | --- | --- |
| `--dimensions` | `SWX_FEATURES_DIMENSIONS=1` | The equations, the dimensions, the start and end conditions and their references, the replaced edges, the repeated features and components, the changed bodies and components, the shells, the scales, the sweeps and lofts, the combined, moved, copied and deleted bodies, the reference geometry and its parents, the sketches and the cosmetic thread of each feature |
| `--faces` | `SWX_FEATURES_FACES=1` | The features of each face |
| `--sketches` | `SWX_FEATURES_SKETCHES=1` | The geometry, dimensions and relations of each sketch |
| `--json` | `SWX_FEATURES_JSON=1` | All of this, the metadata and the properties as indented JSON instead of text |

An option overrides its variable, also with `=0`.

Colours are only in the JSON, as in `"#ff8000"`: `colour` of a configuration (the part),
of a feature that has its own one, and of each entry of `bodies` and `faces`. `body` of a
face is the index in `bodies`.

The JSON always has everything, whatever the other options are. Its lengths are
in metres and its angles in radians. `null` means that something is absent or not
known, and `limitations` lists what could not be read. A file that cannot be read
has an `error` instead, and the exit code is 1. `version` changes when members are
renamed or removed, but not for new ones.

The metadata and the properties have the same names as in the output of `swx_dump`:

| Member | Contents |
| --- | --- |
| `global_properties` | Properties of the file and metadata such as `Author` and `LastSaveDateTime`, as text |
| `properties` of a configuration | Its properties and those of the file that it does not replace, as text |
| `typed_properties` | The properties of the file, or only those of the configuration, with their type and formula |
| `mass_properties` | Mass, volume, surface and inertia as of the last save, in kg and m |
| `cut_list` | Items of the cut list with their properties |

Some files still have properties of configurations that are not in their list, probably
because they were deleted. These are in `unlisted_configurations`.

The file also has `model_version`, `length_unit` and `active_configuration`. Previews
are left out. Only the tool needs `nlohmann_json`, the library does not.

`ReadFaceHistory` in `openswfeat/face_history.h` finds the features of a face. It
takes a list of `face_ids` from the `libopenparasolid` model of the part.
`IsSameFace` compares it with the face that the end of a feature refers to, and
`IsMatedFace` with one of the `openswx::MateReference::faces` of an assembly that uses the part.

## Scope

| Data | State |
| --- | --- |
| Name, object number, order | Read |
| Rolled back | Read |
| Class | Read. If several are possible, they are listed instead |
| Suppression in each configuration | Read, with its source. Unknown for some features, mostly holes and sheet metal |
| Folders | Start only. What a folder contains is not read |
| Lights and cameras | Not read. They are stored elsewhere |
| Features of a face | Read, including those behind patterns, mirrors and shells |
| Colours | Read for the part, for each feature that has its own one, and in the tool also for the bodies and faces, from the Parasolid data. A face shows its own colour or that of its feature, then that of its body, then that of the part. Not read are transparency, textures, the names of appearances and the default colours for each type of feature |
| Dimensions of features | Read, with their tolerances: lengths, angles, counts and factors. What is not certain is listed as unreadable |
| Dimensions in sketches of drawings | Read with the model geometry that they refer to, see `openswfeat/drawing_dimension.h`. References to centre lines are not read |
| Equations and global variables | Read for each configuration: text, target, expression, comment, state, the names they use and the name of a linked file. The value is absent where SolidWorks does not store it. Not read is whether angles are in degrees or radians. See [Equations](#equations) |
| Thickness of sheet metal | Read for each configuration, and for the features that use it. A use that is not certain is left out |
| Parameters of sheet metal | Read for the folder and for each body: bend radius, thickness, K-factor, bend allowance or bend deduction, and the relief. Not read are bend tables, and the width and depth of a relief without a ratio. See [Sheet metal](#sheet-metal) |
| Edge flanges, hems and sketched bends | Read: edges or fixed face, angle, length, position, direction and what differs from the parameters of the body. Their sketches have the outline of each bend. A flange whose outline was edited can be without a length. Absent and reported for hems if it is not certain which allowance they have, and the vertex of a flange if the file has lost it |
| Unfolds, folds and flat patterns | Read are the fixed face and the bends of unfolds and folds. What is not certain is counted as unreadable or reported, as for flat patterns of older files without a fixed face |
| Shells | Read: the thickness, the direction, the removed faces and the faces with a thickness of their own. What is not certain is absent and reported. See [Shells](#shells) |
| Scales | Read: the factor and that the centroid stays where it is. Different factors for each direction and other centres are reported. See [Scales](#scales) |
| Imported surfaces | `moRefSurface_c` has no values of its own. Its content is one body, all of whose faces name the feature in their `FaceHistory`. This is so for all 314 of them in other files |
| Mitered flanges | Read: the edges, the gap, both offsets, the position and what differs from the parameters of the body. The sketch with the role `profile` has the profile. Edges between faces of an uncertain kind are counted as unreadable. See [Sheet metal](#sheet-metal) |
| Helices and spirals | Read: how they are defined, height, pitch, revolutions, start angle, both directions, taper and radius. Where a variable pitch or diameter changes is not read and reported. See [Helices](#helices) |
| Curves through points | Read: the points and the coordinate system that they are in. The path of the file is left out. See [Curves through points](#curves-through-points) |
| Closed corners | Read: the type, the gap, the ratio, whether the bend region is open, and the faces that are extended, with those that they are extended to if the file has them. Whether the bend region is open is absent and reported for a few. See [Sheet metal](#sheet-metal) |
| Rips | Read: the edges with the direction of each, and the gap. Which wall becomes shorter is not told. See [Sheet metal](#sheet-metal) |
| Broken corners and cross breaks | Read: fillet or chamfer, the size, and the selected edges and faces. For a corner trim the corners and their relief instead. For a cross break the angle, the radius, the direction and the face. Not read is whether the relief is centred on the bend lines. See [Sheet metal](#sheet-metal) |
| Wrapped sketches | Read: the type, the thickness, the direction, the method, the faces and the pull direction. The sketch has the role `profile`. See [Wraps](#wraps) |
| Form tools | Read: the name of the file, the configuration, the angle, the link, and what the flat pattern shows if the feature tells it. The places are the points of the sketch with the role `position`. Settings of older files are absent and reported, and the direction is not read. See [Form tools](#form-tools) |
| Hole wizard holes | Read: the type, the standard, the size, the dimensions of each part independent of the language, and the face or plane where the hole starts. The centres are the points of the sketch with the role `position`. A few dimensions are absent because SolidWorks has not stored them. The start is absent for 3D sketches. In an assembly, it has the component, and tells whether a feature of the component or of the assembly has made the face. See [Holes](#holes). The dimensions are also those of the profile sketch, with names in the language of SolidWorks |
| Plane sketches | Read: lines, circles, arcs, ellipses, parabolas, conics, splines, texts, construction lines, points and the position in the part. Not read are the outlines of texts, whether they are bold or italic and which curve they follow, and the formula of a curve. A sketch without any points is read as empty, such as the bend lines of a flat pattern that was never shown. If copies of a sketch contradict each other and it is not certain which one counts, or if it is not certain whether a sketch is empty, this is reported |
| 3D sketches | Read as plane sketches, in the coordinates of the part. Sketch planes are not read |
| Dimensions of sketches | Read, with their tolerances, and whether they drive the sketch or only measure it. What is not certain is listed as unreadable |
| Relations of sketches | Read, with the curves and points that they refer to. Geometry outside of the sketch is only marked as such |
| End conditions of extruded bosses and cuts | Read for both directions, with the direction and the side that a cut removes. If the user has selected a direction, such as an edge or an axis, it is reported with its reference. The extrusion is then not perpendicular to its sketch in general |
| Start conditions of extruded bosses and cuts | Read, with the direction of an offset. Unknown where the fields do not fit |
| Faces, planes and points that the ends of extrusions, revolutions and hole wizard holes and the starts of extrusions refer to | Read as the feature that made the face, the plane, or the sketch with the point. Points have their coordinates. Absent if this is not certain. A face also has the steps that find it in the body, if the class of its steps is certain |
| Edges of fillets and chamfers | Read as the two faces that meet at each edge. This includes the edges that SolidWorks adds because they continue selected ones smoothly, and those of selected faces. What is not certain is counted as unreadable. Face fillets, full round fillets and chamfers of a vertex have no edges |
| Types and sizes of fillets and chamfers | Read are the type, the profile, the radii with the edge or face of each, the radii at the vertices and points of variable fillets, the face sets, and the mode, distances, angle and flipped edges of chamfers. See [below](#sizes-of-fillets-and-chamfers) for what is missing. What is not certain is absent and reported |
| Features that patterns and mirrors repeat | Read. What is not certain is counted as unreadable, mostly holes next to other holes. Of a pattern of bodies, only the number of bodies is read. A few patterns have neither where it is expected and count as unreadable, too. |
| Places of patterns and mirrors | Read for linear and circular patterns and for mirrors: directions, axis or plane with their references, numbers, distances, angles, how the end is given, skipped instances and whether only the geometry is copied. Read for sketch patterns: the sketch with the points, and the centroid or selected point that moves to them. Read for patterns that fill an area: the layout, the distances, the margin, the boundaries, the direction and the place of each instance. Not read are directions that a dimension gives, the side of the distance from the end, patterns along curves, and mirrored parts. Some mirrors have no plane in the file. What is missing is reported |
| Patterns and mirrors of components in assemblies | Read: the components that they repeat, also through another pattern, what they generate with its seed, position and placement, and the directions, axis or plane like those of features. For mirrors, also how each component is turned and what of it is mirrored. Not read are the component of a reference to something in a component, how far each instance of a linear pattern turns, for which only the placements tell it, and the options of patterns along sketches, curves and other patterns. In older files, it is not known what of a component a mirror shows. What is missing is reported |
| Components that features of an assembly change | Read for cuts, holes and what repeats them: their scope, with the path to each component, whether it is all components, and whether the parts get the feature, too. Also which of them it has really changed, with the number of bodies. Not read is whether the user or SolidWorks has selected the components. What is not certain is absent and reported. See [Features of assemblies](#features-of-assemblies) |
| Sketches that features start from | Read for extruded and revolved bosses and cuts, ribs, base and mitered flanges, sketched bends, helices, holes, sweeps and lofts. Several features can use the same sketch. Absent if it is not certain. Guide curves of sweeps and lofts are read as well, unless they are edges. Not read are surface sweeps and lofts |
| Contours that a feature selects of its sketch | Read from the plane sketch: the whole sketch, or the curves around each selected contour or area. A curve that others cross can be there with only a part of it. Which part is not read. The selection is unknown for most 3D sketches of parts that select contours anywhere, for a few plane sketches, and for a sketch that another feature uses again with other contours |
| Drafts of extruded bosses and cuts | Read for both directions: none, inward or outward, with the angle |
| Merging of extruded and revolved bosses | Read |
| Reference planes, axes, points and coordinate systems | Read as points and directions in the part. How planes, axes and points were made is read if it was seen in SolidWorks 2025. What they refer to is read, see [Parents](#parents-of-reference-geometry). Some coordinate systems are not certain, see [below](#points-and-coordinate-systems) |
| Combined, moved, copied and deleted bodies | Read: the operation, the transform, the number of copies and the selected bodies, or the inserted part that is moved. What is not certain is absent and reported, as are most of these values in files of older versions. See [Operations on bodies](#operations-on-bodies) |
| Bodies that a feature changes | Read as the feature that made each body or was the last to change it, with the number of bodies that result. Not read is whether the user selected the bodies or left the choice to SolidWorks. Most fillets, chamfers and shells do not list their bodies. What is not certain is counted as unreadable |
| Walls of thin extrusions and revolutions | Read: the side of the sketch, the thicknesses and the caps. The rounded corners of open sketches are not read |
| Axes of revolved bosses and cuts | Read as a point and a direction in the part, with the sketch or the reference axis that contains the line. The feature is absent if the line is an edge of a body |
| End conditions of hole wizard holes | Read |
| End conditions of revolved bosses and cuts | Read, with the direction. The direction is unknown for some of them. The angles are among the dimensions |
| Sweeps | Read: the profile orientation, twist, direction, circular profile, path edge, tangency at both ends, thin wall, whether the result is merged, and the further options. The path alignment is only known if there is none or a minimum twist. See [Sweeps and lofts](#sweeps-and-lofts) |
| Lofts | Read: the tangency at both ends, the influence of the guide curves, whether the loft is closed, the thin wall, whether the result is merged, and the smoothing. See [Sweeps and lofts](#sweeps-and-lofts) |
| Simple holes | Read: the diameter, end condition, depth, end reference, offset and draft. What is not certain is absent and reported. See [Simple holes](#simple-holes) |
| Cosmetic threads | Read: side, end, diameters, length, standard, type, size, callout and all places. The pitch is only known for some sizes that were selected from a standard. Copies without a text refer to their original. What is not certain is counted as unreadable |
| Drawings | Not supported |

Files of SolidWorks 2025 were compared with its API. Older files were only
checked for contradictions.

## Stored data

SolidWorks also writes an XML summary of the features. It is not used, because it
can disagree with the model. All data comes from these streams:

| Stream | Used for |
| --- | --- |
| `Contents/CMgrHdr2` | Names of the configurations, their order and numbers N |
| `Contents/Config-N-ResolvedFeatures` | Features of a configuration in the order of the tree, as they were last computed. Often missing for configurations that have never been active |
| `Contents/Config-N` | What the features of a configuration share, such as equations. Also features that an equation needs, see below |
| `Contents/CnfgObjs` | A list for each configuration with the object number and state (1 = suppressed) |

A configuration can be changed while another one is active. Its features are then
outdated, but `CnfgObjs` is not, so its state wins. It does not list every
suppressed object. A missing entry therefore says nothing.

A feature consists of its class, an object with the name and its data:

| Bytes after the name | Contents |
| --- | --- |
| 0 | u32, bit 0 is set if it is below the rollback bar. The other bits are not known |
| 4 | u32, flags |
| 8 | u32, object number |
| 12 | u32, zero |
| 16 | Text, then u32 zero, a reference to another object, u16 number of inputs and the inputs |
| after the inputs | u32 zero, u16 with 1 if it is suppressed, 6 bytes, u32 number of the operation, u32 flags |

An input can be an object that is stored in place. Its size is not known, and
neither is then the place of the last field. The number of an object that is
stored elsewhere has 16 bits, or `7fff` and 32 bits if it is `7fff` or more.

Only the first object of a class has the name of the class. The others have its
number. How the numbers are found is described in `src/feature_stream.cc`. If they leave
several classes open, what is stored behind a feature can decide, see
`src/class_proof.cc`: only sketches have geometry, only extrusions and revolutions have
their ends, only cosmetic threads have their data, and folders such as the one of the
materials exist once. Groups of aligned dimensions (`moAlignGroup_c`) can have the
geometry of an empty sketch in front of them, but no other one.

SolidWorks writes an object where it is needed first. If an equation needs a feature,
such as the first sketch and its extrusion, the feature is therefore in
`Contents/Config-N`. A sketch can be among the inputs of its extrusion there. The stream
of the features then only has the number (u16) of the object, directly in front of the
next feature of the tree. These features are read, too, and put at this place. If the
numbers do not fit to exactly one feature each, the features without a place are left out
and reported.

The stream begins with the number of its first class (u32) and the number of entries
(u16). The first entries can be features that are stored elsewhere, each with its number
(u16), which is less than that of the first class. Files up to
SolidWorks 2014 lack the number. All numbers are then tried, and what fits with one
of them counts as possible. As a test, the number was hidden in 2024 streams that have
it. In 1930 of them the right class was always among the possible ones, though fewer
classes were certain. In the other 94, a class of a feature is declared in
`Contents/Config-N`, and all classes stayed open.

### Classes of features

The fields behind the name, see above, and the dimensions also exclude classes:

- Features that are made from sketches always have inputs. Fillets, bends and bodies of
  sheet metal never have any. A hole of the hole wizard has at least two.
- The number of the operation is 101 if the feature changes no body. Features that
  change one have greater numbers.
- The flags directly behind the name differ. Bit 0 is set for chamfers and split lines,
  but not for fillets, patterns, sketches and extrusions. One of the bits `8e` is set for
  many cuts, but never for a boss. A boss can have bit `40` without them, a cut cannot.
  The low 9 bits of a `moICE_c`, which can be both, are always `140` for a boss or `1ca`
  for a cut. The highest bit is never set for a `moBaseBody_c`.
- Cosmetic threads always have the flag 0x100 behind the number of the operation.
- Extrusions and revolutions with several inputs that are all stored elsewhere have ends.
  Library features have such inputs, but no ends.
- Split lines and mirrored bodies have no distance as a dimension.
- The flag 0x200 tells `moFoldUpDownSketchFolder_c` from the bends next to it.
- The end of a folder has a general class like `moFtrFolder_c`.
- A fillet has a radius as its dimension, a chamfer never has one. Only holes of the
  hole wizard have the list with the names of their dimensions.

These rules have no exception in any feature whose class is certain, in about 4900
files. If they contradict each other, the class stays open.

## Dimensions

A dimension of a feature is an object of a class such as
`ParallelPlaneDistanceDim_c` or `ThreeDRadiusDim_c`, the number of its uses (u32)
and a parameter. The parameters of a sketch have zero instead of the first two.
A parameter consists of its class, an object with the name and its data:

| Bytes after the name | Contents |
| --- | --- |
| 0 | u32, zero |
| 4 | u32, flags |
| 8 | u32, `ffffffff` instead of an object number |
| 12 | u32 zero or one, text |
| after the text | u16 zero, or another object with a text and the class of the names. This text is not the name |
| then | The value: u32 for `moIntegerParameter_c`, else f64 in metres or radians |
| after the value | u8, tolerance, u32 number |

The tolerance is zero (u16) or an object `moDimTolerance_c`: type (u32, as in
`swTolType_e`), u32 zero, upper and lower deviation (f64), 25 bytes, the fits of
the hole and the shaft (text), 36 bytes, three texts and u32 zero. The stream
also keeps values that the type does not use. They are left out.

The class of the parameter can be declared in `Contents/Config-N`, whose class
numbers precede those of the features. If the numbers leave a count and one other class,
the size of the value decides: the fields behind it only fit for one of them. If they leave
lengths and angles, a parameter with the value 2π shows that the class is that of angles.

A dimension belongs to the last feature before it. If that one is stored inside
another feature, the numbers tell them apart: a feature gets its number after its
dimensions, and the difference is small. Behind the dimensions of the outer feature, none
follow for those inside. Numbers that do not fit are common: those of dimensions that
were added later are greater, and those of library features and other copied features are
from the part that they come from. Dimensions behind a sketch belong to an object that is
not recognised. They are only counted.

A cosmetic thread can be stored inside another feature. It only has a length, which can be
absent, and then a diameter. An `AngleDim_c` or `moRevolvedRadiusDim_c` behind it thus
belongs to the revolution around the thread, whatever its number is. This fits to the data of
the threads: 475 of these diameters are neither the major nor the minor diameter of the
thread in front of them. A length behind the diameter belongs to the extrusion or simple hole
around the thread. Other dimensions behind the diameter are only counted. They can be those
of an inserted part, with names such as `D1.Sketch1`.

The dimensions of a class have a fixed order, but a few features have the same name twice.
A mitered flange has two dimensions D2 and two D3, a length and a factor each, and broken
corners can have the name D1 for a radius and for a distance. Both are returned, unless they
are equal. If a feature is stored several times, different values with the same name are not
certain.

Features can share a dimension, such as the thickness of sheet metal. SolidWorks
shows it at each of them, but stores it once in `Contents/Config-N`: directly in
front of the first `moEnvFolder_c`, a number (u16) is followed by as many
parameters. They end with the u8 behind the value. The list can also have entries
with a name like `D1`. Only sketches are known to use them, so they are not returned as
shared dimensions. An entry that the stream has already stored in front of the list is only
the number (u16) of this object. Its name is not known, so the list is reported as
incomplete, unless all earlier parameters have names like `D1`.

A feature that uses such a dimension has the object that shows it and the number of its
uses (u32), but only the number (u16) of the parameter. Each entry of the list takes two
numbers behind that of its class. The dimension counts if the class of the object fits to
its value. If this class is not known, the value has to follow within 1000 bytes: u32
`ffffffff`, the value, 16 bytes and the value again. If the class of the parameters is
declared in front of the list, their numbers only come from the sketches that use them: all
uses have to fit to entries of the list, and only one solution may be possible.

SolidWorks also stores dimensions that it does not show. A sketch also keeps the
earlier states of its dimensions and those that the user has deleted. Its constraints
mark them as outdated, and they are left out. This matters for holes of the hole wizard:
if the user replaces one of their dimensions, the old one no longer fits to the hole. Of
1080 references from equations to dimensions of sketches, none is to a deleted one.

## Colours

An object `moVisualProperties_c` describes how something looks. Its fields are listed in
`src/visual_properties.h`. The first one in `Contents/Config-N` is that of the part.
Those of the features follow the size of the part in `moTransRefPlaneData_c`: their
number (u32), and for each the number of the feature (u32) and the object.
`Contents/CnfgObjs` has them as well.

As a test, both lists were compared in 4448 parts, where both could be read. 2822 colours
are in both, and none of them is different. Of the 5465 features with a colour and with
faces, 4925 have it on all of their faces, 156 on some and 384 on none. Most of the 384
are of the classes `moRefSurface_c` and `moBaseBody_c`, with faces in other colours.

`moFeatColorTab_c` only has the default colours for each type of feature.

## Equations

The equations of a configuration are in the object `moRelMgr_c` of `Contents/Config-N`:
their number (u16), the equations, the number of values (u16) with a name and f64 for each
of them in older files, the path of the linked file, a u32 that is one if there is such a
file, 12 bytes, and the number (u16) of disabled equations with these equations.

An equation is a `moRelation_c`: its text, u8 with the bits 1 (not solved) and 8 (not in
this configuration), u8 with the bits 2 (always set), 1 (not in this configuration) and
4 (disabled), u8 one if it is linked, and three zeros. Then follow the target, the parts of
the expression and the right side as a text. This last text can be outdated, so everything
is taken from the text of the equation. The zeros behind the first tag of the target tell
what it is: four and an object for a dimension, two for a global variable, and six for a
feature. Without an object, SolidWorks has not found the name.

| Value | Where it comes from |
| --- | --- |
| Dimension | f64 in metres or radians, or a number, behind the target. Its type is that of the parameter |
| Global variable that another equation uses | Text in front of its name in that equation |
| Global variable that is set to a number | The text of the equation |
| Other global variables | Not stored, so the value is absent. Nothing is computed |

Numbers without a unit are in the units of the document, which are `length_unit` in the
JSON. Whether angles are in degrees or radians is not read.

SolidWorks stores a dimension with the first equation that uses it, and not with its
feature. The dimensions of the features include these. A sketch moves there as a whole, with
its curves, dimensions and relations. Only its placement and the selected contours stay with
the feature. Such sketches are read as well. They also show that a feature is a sketch if
its class is not certain. In a suppressed sketch, the dimension can have a new value while
the curves still have the old one.

This was compared with the API of SolidWorks 2025 for the synthetic parts in
`verification/equations-001` of the test data.

## Extrusions

An extruded boss or cut has an object `moEndSpec_c`:

| Byte | Contents |
| --- | --- |
| 0 | u16, zero |
| 2 | u32, 1 if it has a single direction |
| 6 | u32, 1 if a cut removes what is outside of the sketch. Can also be set for a boss |
| 10 | u32, 1 if the direction is reversed |
| 14 | u16, zero |
| 16 | u32, end condition as in `swEndConditions_e` |
| 20 | u32, end condition of the second direction |

If the user has selected a direction, an object `moDirectionSpec_c` replaces the first
u16: u32 one, u16 one, a reference as described below and u32 three. The fields from byte 2 on
follow. The size of the reference is not known, so they are searched, and only count if
they fit at a single place.

The number of the class `moEndSpec_c` is not always known. The fields then have to fit.
Two blind directions are all zero and prove nothing on their own. They count if the object
behind them has the same class as the one behind other ends in the stream.

The start is in an object `moFromEndSpec_c`. In front of it are a u32 zero and three
u32 that are 0 or 1. The first of them is 1 if a boss is merged with the bodies that it
touches. The meaning of the others is not known. For an extrusion up to a body, the
second one is another number. Whether the result is merged and the body are then not
read.

The number of this class is not always known either. It is certain if the first u32 is 1,
or if the drafts below are in front of the object and have no dimensions. The first u32
of the object is:

| Value | Start |
| --- | --- |
| 0 | Plane of the sketch |
| 1 | Surface, face or plane. The reference follows |
| 2 | Vertex. The reference follows |
| 5 | Offset. Its dimension follows, and then a u32 that is 1 if the direction is reversed |

The direction is only read if the dimension has the usual size. A text in it, for
example, changes the size, and the direction is then unknown.

The drafts are between both objects, too:

| Size | Contents |
| --- | --- |
| 12 | u8 zero, u8 one, u16 zero, f64 |
| 8 | u32 for each direction, 1 if it has a draft |
| 8 | u32 for each direction, 1 if the draft is outward. The section then becomes larger away from the sketch |
| 4 | u32, 1 if the surface is translated for an offset from it, see below |
| 4 | Not known |
| | For each direction the object that shows the angle, or a u16 zero |

Without dimensions, these fields begin 72 bytes in front of the `moFromEndSpec_c`.
Otherwise, they are found by the dimension behind them. The dimension can remain if the
draft has been switched off. The angles are the dimensions D3 and D4 of the feature. An
angle is absent if this dimension has another name or does not exist.

An offset from a surface can be reversed, and the surface can be translated instead of
taking the same distance everywhere. The latter is the u32 above. The offset is reversed
if the u32 that begins 32 bytes in front of the `moFromEndSpec_c` is 1. This was compared
with the API of SolidWorks 2025 for 3 simple holes, and with the options that 4 cuts were
created with. The part is in `verification/sweep-options-001` of the test data.

A thin feature has an object `moThinSpec_c` behind the `moFromEndSpec_c`, or behind the
`moRevEndSpec_c` of a [revolution](#revolutions). It begins with two objects that show
the thicknesses. These fields follow:

| Size | Contents |
| --- | --- |
| 4 | u32, 1 if both ends are closed with caps |
| 8 | f64, thickness of the caps |
| 8 | f64, not known |
| 4 | u32, type of the wall: 0 one side, 1 other side, 2 both sides with half of the thickness, 3 both sides with a thickness for each |
| 4 | u32, 1 for a revolution |
| | Object that shows the radius of rounded corners, or ten zeros and the end of the feature |

The thicknesses are the dimensions D5 and D6 of an extrusion, and D3 and D4 of a
revolution. An object that shows a dimension is recognised by its beginning: tag, 16
bytes, u16 0xffff, u16 zero, u8 one or three, u32 0xffffffff.

The references of the ends are between both objects, in the order of the
directions. That of the start is directly behind its condition. All classes of
references have the same fields:

| Size | Contents |
| --- | --- |
| | Tag of the reference, such as `moSingleFaceRef_w`, `moPlaneRef_w` or `moPointRef_w` |
| | Two more tags |
| 4 | u32, 2 |
| 39 | Not known |
| 36 | 16 bytes 0xff and 20 zeros |
| 4 | u16 version, u16 zero. Missing in older files |

A reference to a plane or a point of a sketch continues with the u32 number of this
feature and its u32 time. One to a face or a vertex of a body has a list instead. It
begins with the bytes `7d c3 94 25 ad 49 b2 54`, which are repeated, and a u16 zero.
Then each face has these fields: tag, u16, tag, document, u32 number of the feature, u32
time and further numbers. The first face is the selected one, and its neighbours
follow. Of a vertex, all of them are faces that meet there.

The time and the numbers are the same as in the list of this face in the body, see
[Faces](#faces). Instead of the kind of the step there is the class of the first tag:

| Class | Kind | Numbers | | Class | Kind | Numbers |
| --- | --- | --- | --- | --- | --- | --- |
| `moBendEndSurfIdRep_c` | 39 | 2 | | `moBendModifiedSurfIdRep_c` | 61 | 1, step |
| `moEndFaceSurfIdRep_c` | 40 | 2 | | `moPLineSurfIdRep_c` | 62 | 1, step |
| `moRadiateSurfIdRep_c` | 44 | 2 | | `moShellSurfIdRep_c` | 65 | 0, step |
| `moSweepSideSurfIdRep_c` | 46 | 2 | | `moSketchPatternSurfIdRep_c` | 66 | 1, step |
| `moThinClosingSurfIdRep_c` | 47 | 2 | | `moFilletSurfIdRep_c` | 72 | 1 |
| `moUnBendSurfIdRep_c` | 48 | 2 | | `moFromSktEntSurfIdRep_c` | 74 | 1 |
| `moWzdHoleSurfIdRep_c` | 49 | 2 | | `moSimpleSurfIdRep_c` | 77 | 1 |
| `moCirPatternSurfIdRep_c` | 52 | 1, step | | `moThinOffsetSurfIdRep_c` | 78 | 1 |
| `moCurvePatternSurfIdRep_c` | 54 | 2, step | | `moEndFace3IntSurfIdRep_c` | 81 | 3 |
| `moDerivedSurfIdRep_c` | 55 | 0, step | | `moSideFace3IntSurfIdRep_c` | 82 | 3 |
| `moIndirectSurfIdRep_c` | 56 | 0, step | | `moFromSktEnt3IntSurfIdRep_c` | 83 | 3 |
| `moLPatternSurfIdRep_c` | 57 | 2, step | | `moCirPatternSurfIdRep2_c` | 124 | 2, step |
| `moMirPatternSurfIdRep_c` | 59 | 0, step | | `moSurfaceIdRep_c` | not known | 0 |
| `moSimpleCavitySurfIdRep_c` | not known | 1 | | `moSimpleCoreSurfIdRep_c` | not known | 1 |

Classes with "step" have the next step, with the same fields, between the time and their
own numbers. The class of the second tag is always `moFR_c`. `moDerivedSurfIdRep_c` has
one more number here, which is zero. The lists of sheet metal parts also have edges,
`moSegmLeftTrimEdgeIdRep_c` and `moSegmRightTrimEdgeIdRep_c`, with two numbers.

The document is mostly the u16 number of an object that is stored earlier. The first
step of a document has the object itself, a `moExtObject_c`:

| Contents |
| --- |
| Path and name, each a `moCStringHandle_c` with a text |
| u16; u8; u32 time; up to three texts |
| u8 zero; a u8 that older files lack; 16 bytes |
| Name of the configuration as text |
| 12 bytes, or 16 if the second u8 is 8 |

The number of a class does not always tell which one it is. But it means the same one
in the whole stream, and classes that are declared later have greater numbers. All
lists of faces are therefore read together: each shows with the place of its next face
how many numbers a class has. A face is absent if several classes are still possible.
If the lists contradict each other, each face has to be clear on its own.

A point follows the number -12345, which is stored three times as an i32: u32 zero,
u16 version, 14 zeros, u32 0xffffffff in newer files, and three f64 in metres.

The objects have no name. They are recognised by the number of their class, and belong
to the last feature before it. Cosmetic threads in between are skipped, because
they are stored inside the feature that they belong to.

## Edges of fillets and chamfers

The classes `Fillet_c`, `VarFillet_c` and `Chamfer_c` first have the list of their new
faces, a u16 with the number of edges and then, in the same order, the edge that each
of these faces replaces:

| Size | Contents |
| --- | --- |
| | Tag |
| 8 | u32 one, u32 zero |
| 4 | u32 number of entries |
| 8 | Not known |
| 18 | The mark of a list of faces and a u16 zero, as above |
| | The entries |

An entry is a face as above, a u16 zero, or the number of a face that is stored
already. The edge is between the first two faces, and the others are at its ends.

Objects are numbered in the order in which they begin, and in a list of faces all of
them are known. The numbers of its faces are therefore certain as soon as one number is.
How it is found, also with the help of the numbers in other lists, is described in
`src/face_numbers.cc`. The face can also be in a list of `Contents/Config-N`. An edge
counts as unreadable if one of the first two faces has only a number that is not certain.

The faces of a face fillet are stored in the same way, but without the number of edges
in front of them.

References to selected edges can also be in front of the number. They have zero there.

More references to the selected edges follow. They have the same fields behind those
that all references begin with, or only the number of an edge of the list. References
of dimensions look the same as those of edges. This is why only the list is used.

## Sizes of fillets and chamfers

`Feature::fillet` and `Feature::chamfer` have the values, `swx_features --json` writes
them as `fillet` and `chamfer`. An edge is given as its index in `replaced_edges`.

Behind the replaced edges are lists of what the user has selected, first edges and then
faces: tag, u16 count, references. A reference to an edge continues with u16 version,
u16 zero (both missing in older files), u8 zero and the number of the object that is the
replaced edge. The last replaced edge always is a selected one and has the greatest of
these numbers. The others then follow from the order. The highest bit of the u32 behind
the tags of the reference tells that the user has flipped the edge.

Each size is an object with one dimension or more and one reference, which is behind
the first dimension:

| Feature | Dimensions of a size | Reference |
| --- | --- | --- |
| Fillet | Radius, second radius if it is asymmetric, rho or radius of a conic | Edge or face |
| Variable fillet, end of an edge | Radius, second radius if it is asymmetric | Vertex, then u16 version, 6 zeros, u32 one and three f64 |
| Variable fillet, point on an edge | Radius | Edge, then the end of the edge with its point and an f64 in percent |

The settings of a fillet follow the sizes:

| Size | Contents |
| --- | --- |
| 1 | Whether it continues along smooth edges |
| 7 | Zeros |
| 3 | u8 two, or zero or one for a face fillet; u8 two; u8 one for edges, two for faces, 32 for an asymmetric face fillet |
| 5 | Zeros |
| 1 | Whether there is one size for everything |
| 4 | Whether the curvature is continuous |
| 16 | Two f64 1/2 |

The last 12 bytes of the feature are u8 whether it is asymmetric, the u32 profile twice
and 3 zeros. The profile is 0 for a circle, 1 for a conic with rho, 2 for a conic with a
radius and 3 for a chamfer that SolidWorks makes like a fillet. A face fillet has a list
of faces for each of its two sets, a full round fillet one for each side and one for the
faces between them.

The dimensions of a chamfer tell its mode: a length and an angle, two lengths, one
length for equal distances, or three lengths from a vertex. Behind them are u8 10 and
u8 whether it continues along smooth edges.

Not read are

- the profile of variable fillets, their settings and whether the radius changes
  smoothly or straight,
- on which side of an edge a second radius or the first distance of a chamfer is, and
  which edge of a vertex each distance belongs to,
- setbacks, hold lines and constant widths,
- fillets and chamfers without dimensions, which some older files have.

All values of 49 fillets and chamfers in seven own parts agree with those that the API
of SolidWorks 2025 tells.

## Sketches of features

The first input of an extrusion, a revolution, a rib, a base flange or a helix is the
sketch that it starts from, mostly as the number of an object in the stream. How such a
number is resolved is described in `src/feature_numbers.cc`. If the number fits to several
sketches, it is the one directly in front of the feature, provided that it is one of them.
In the 13032 cases in which the number alone tells the sketch and the one in front fits,
it is always that one. Edge flanges and hems have one sketch for each of their bends
inside, in front of the bends or behind them. Holes have their sketches inside, too. A
hole wizard hole first has the one with its positions and then the one with its section.
Its cosmetic threads can be in between. [Form tools](#form-tools) have theirs inside as
well.

The result was compared with the XML summary, which names the sketches of some features.

Sweeps and lofts name their sketches with the number of the feature in references, which
are described in `src/sketch_use.cc`. A sweep first has its profile, then the point where
the profile meets the path, and then the path, which can also be a curve such as a helix.
Without a profile, the section is a circle with a dimension. A loft has the number of its
sections and then the sections in their order. The XML summary does not name these
sketches. Where the inputs of the feature could be resolved, they are the same sketches.
In parts made for this purpose, they agree with the API of SolidWorks 2025. A sweep
along an edge has no path that is a feature, but the edge itself, see
[Sweeps and lofts](#sweeps-and-lofts). A path of several curves or edges is reported as
uncertain, like a loft that starts at a face.

The number of guide curves follows behind the path or the last section. In a loft without
guide curves, the number of centre lines is behind it. If it does not
agree with the references behind it, for example because a guide curve is an edge, this
is reported as well.

## Bodies of features

Behind the name of a feature, or behind the sketches and threads that are inside of it,
are ten zero bytes and these fields:

| Contents |
| --- |
| u32 one |
| u16 number of resulting bodies, and their numbers |
| u32 one if the feature changes bodies, then a u16 number of these and their numbers |
| u16 zero |
| u32 number of ids, at least one for each resulting body, and these u32 ids |
| u32 zero or three |
| u32 zero or one |

The numbers of the bodies are u16, or `7fff` and a u32. Each result gets a new number.
A later feature that changes the body refers to it with this number, so that the bodies
can be followed through the tree. For example, a cut has the results 91, 90 and 89 and
changes 93 and 95, which are the results of two earlier bosses.

This was compared with the API of SolidWorks 2025 for bosses and cuts of a synthetic
part, which change one to four of four separate bodies. The bodies and their order are
the same. In other parts, about 9700 of 9800 numbers were found as the result of an
earlier feature, and none is changed by two features. After saving, the API reports
the changed bodies as selected ones, even if all bodies were chosen. The choice itself
was not found.

## Reference planes and axes

Behind the name of a plane or an axis are other fields and then:

| Contents |
| --- |
| three f64, size that is shown |
| u32 up to 5 |
| 10 zeros, or 6 in older files |
| an object with the geometry |

The class of the object depends on how the plane or axis was made, such as
`moDefaultRefPlnData_c` for the first three planes or `moPlaneInterAxisData_c` for the
line in which two planes meet. All classes begin in the same way. For a plane:

| Contents |
| --- |
| three f64 origin, three f64 normal |
| u8 one and 9 f64 rotation, or u8 zero |
| three f64 translation, f64 scale |

As for [threads](#cosmetic-threads), a point p of the part becomes p·R + t. The columns of
the rotation are the axes of the plane, the third one is its normal, and the origin
becomes zero. For an axis:

| Contents |
| --- |
| three f64 start, three f64 end |
| f64 distance from the origin back to the start, f64 distance to the end |
| three f64 direction, three f64 origin |

A plane or axis is only read if these fields agree with each other. This is so for all
but 3 axes of about 15200 planes and 6300 axes. The axes of revolutions that refer to a
reference axis have the same line.

The class also shows how the user made the plane, axis or point. Only classes that
were created with SolidWorks 2025 are used, for example `moFaceRefPlnData_c` for an
offset. For others, such as `moFixedRefPlnData_c`, it is unknown. It is also unknown if
the stream does not show for certain which class an object has.

## Points and coordinate systems

They have their position in place of the size. Behind it are the same u32 and zeros.
Then follows the object with the geometry of a point, or the object for the origin of
a coordinate system, which ends with the origin. A coordinate system goes on with:

| Contents |
| --- |
| u16 and u16 for two axes: 1 is x, 2 is y, 3 is z |
| two objects with a direction, each can be missing |
| three u8 for reversed axes |
| three f64 origin, u32 one if it is moved by numbers |
| u32 one if it is turned by numbers, three f64 angles |

The axes are not stored here but calculated by SolidWorks:

| Given | Axes |
| --- | --- |
| Angles | Turned around x, then around the new y, then around the new z |
| x and y | y is kept, x is made perpendicular to it |
| y and z | z is kept, y is made perpendicular to it |
| x and z | x is kept, z is made perpendicular to it |
| Only x or only z | It is kept, y is the y axis of the part, made perpendicular to it |

The third axis follows from the other two. Older files calculate it before an axis is
reversed, which makes the axes left-handed. All of this agrees with the API for 43
coordinate systems. For older files it agrees with the axes in `Contents/DisplayLists`.

A coordinate system is reported as unreadable if its only direction is parallel to the
y axis of the part, or if z is stored in front of x. The latter only occurs in older
files, and its meaning is not known.

## Parents of reference geometry

Behind the geometry are the references to what the user selected. They have the same
fields as [those of extrusions](#extrusions). Two objects tell which part
of a body is meant: the second tag of the reference, and the one 20 bytes in front of
the list of faces, with a u32 behind it:

| Part | Second tag | In front of the list | u32 |
| --- | --- | --- | --- |
| Face | `moCompFace_c` | `moFaceRef_c` | 1 |
| Edge | `moCompEdge_c` | `moEdgeRef_c` | 1 |
| Vertex | `moCompVertex_c` | `moVertexRef_c` | `ffffffff` |

The type is only read if they agree. An edge is between the first two faces of its
list. Planes and axes have the second tags `moCompRefPlane_c` and `moCompRefAxis_c`, and
points and curves of sketches `moCompSketchEntHandle_c`. Which point or curve it is, is
not read. If a point series was made on a curve, only its first point has the reference.

The references are in the order of the stream. This can be the order of selection and
not the one that the API returns. A coordinate system has that for its origin first, if
there is one, and then those for x, y and z.

All references of the parts that were compared with the API agree. In other files, the
number of references fits the construction for all but 8 of more than 7000 planes and
axes. These 8 are reported as unreadable. All axes between two planes lie in both of these planes.

## Patterns and mirrors

The classes `moLPattern_c`, `moCirPattern_c`, `moMirrorPattern_c`, `moSketchPattern_c`,
`moCurvePattern_c` and `moAPattern_c` have a list of the features that they repeat:

| Size | Contents |
| --- | --- |
| 2 | Tag |
| 2 | u16 number of features |
| 2 each | Number of the feature in the stream |
| 2 | The same tag again |
| 6 | u16 zero, u32 one |

These numbers count the classes and objects of the stream and are not the object
numbers of the features. How the features are found is described in
`src/feature_numbers.cc`. The result was compared with the steps of the faces, which
name the copied feature as well. A pattern can repeat another pattern. Its faces then
have the steps of both.

If a pattern repeats bodies, this list is empty. After the same tag come a u16 zero,
u32 one, u16 zero, u16 one or two and three zero bytes, and then a list of the same kind
with the bodies.

The options follow the list of features or bodies:

| Contents | Meaning |
| --- | --- |
| Tag, u16 zero, u32 one | End of the list |
| Object or u16 zero | `suObArray` with the skipped instances: u16 number, and for each one a tag, two u32 with its position and nine zeros. A circular pattern has `ffffffff` as second position |
| u32 | 2 if only the geometry is copied, else 1 |
| u8 zero, the same tag | |

The inputs that are stored inside of a pattern or mirror come before all of this. They
are the copies of cosmetic threads and bends, or a thread that it repeats. Their number
is that of the inputs in the header. The pattern goes on behind the last dimension of the
last copy.

A linear pattern continues with the dimensions number and distance of the first
direction and then of the second one. A missing dimension is a u16 zero. If an equation
uses a dimension, it is stored with the equation instead. SolidWorks calls these
dimensions D1 and D3 in the first direction, and D2 and D4 in the second one. This was so
for all 578 values of patterns that have them in place. Then follow:

| Contents | Meaning |
| --- | --- |
| u8, u8 | Whether each direction is reversed |
| 4 zeros | |
| Reference, u8 zero | First direction |
| Reference and u8 zero, or u16 zero | Second direction |
| u8 | The second direction only repeats the original |
| u32, u32 | 1 for each direction that ends at a reference |
| References | These ends. The dimensions of their offsets are further behind |

If a direction ends at a reference, the number and the distance are those that
SolidWorks has calculated. If a dimension gives the first direction, the reference is
missing, and the pattern has no direction in the result.

A circular pattern has the dimensions number and step of the first direction and then
of the second one, and behind them:

| Contents | Meaning |
| --- | --- |
| Reference, u8 zero | Axis |
| u8 | Is reversed |
| 52 zeros | Only in some files |
| Dimension or u16 zero, u8 | Whole angle of the first direction, and whether the instances share it |
| Dimension or u16 zero, u8 | The same for the second direction |
| u8, u8 | Whether each direction has steps. In older files, the first one is always 1 |
| u8, u8 | Is symmetric, has a second direction |

The instances of a full circle are a whole angle divided by their number apart, all
others a whole angle divided by their number less one. They turn counterclockwise about
the axis, and those of the second direction the other way.

A sketch pattern has the reference to its sketch behind the options, and then:

| Contents | Meaning |
| --- | --- |
| u32 | Unknown |
| u16 zero, or `moPointRef_w` | The selected point with its reference |
| three f64 | The selected point again, or the centroid of what is repeated |
| u32 zero | |

Each instance is moved by the distance from this point to one of the sketch. In 36 of 39
patterns of other files that could be compared with the geometry, the faces of the
original are at each point of the sketch, up to 92 times. In the other three, some are
missing. It agrees with the API of SolidWorks 2025 for three patterns in
`verification/closed-corners-001` of the test data. One of 43 patterns has no reference
to a sketch and is reported.

A fill pattern (`moAPattern_c`) has behind the options:

| Contents | Meaning |
| --- | --- |
| u16 one, reference | Unknown |
| Reference | The direction |
| Dimensions D5 and D6 | Unknown. Both are zero |
| u32 | 1 for loops, 0 for the rows of a perforation |
| u16, references | Number of the boundaries, and the boundaries |
| u32, u32 | Unknown |
| u32 | Shape of the loops: 0 circular, 1 square, 2 polygon. Without meaning for a perforation |
| Dimensions | Loops: D4 distance of the loops, D5 distance of the instances, D9, D3 margin. Perforation: D1 distance, D2 angle, D3 margin, D9 |
| u32 | Number of loops or rows, which follow |
| u32, u32 | For each: its number, and that of its instances, which follow |
| u32, u8 zero, three f64, f64 one, u8 zero | For each instance: its position, and its distance from the original |
| Dimensions D7 and D8 | Unknown |

The name D5 is there twice. D9 is the number of all instances with the original. Where it does not fit,
or if instances are skipped, the instances are left out and reported. This was compared
with the API of SolidWorks 2025 for 5 synthetic patterns in `verification/fill-patterns-001`
of the test data. All their 252 instances are where the faces of the body are. The only
pattern in other files has these contents, too, and its 475 instances fit its D9.

Not read is whether the loops have a distance or a number of instances, and the number of
sides of a polygon. The API returned the same for all patterns that it has made.

The references are those of the parents of reference geometry. Behind the mark
`c7cfffff`, which is there three times, the reference of a direction or axis has the
start and the end on its line, a point and the direction (8 f64). The reference of a
plane has four f64 with its size, a point and the normal (10 f64). It is the last
reference of a mirror. A mirror of bodies has a point, the normal, u16 zero and the
number of the bodies (u16) in front of their references, and then a u32 that is 1 if
the bodies are merged, in front of the reference of the plane.

This was compared with the API of SolidWorks 2025 for 41 synthetic patterns and mirrors,
and the directions, axes and angles also with the transforms of the instances. Only the
direction that a dimension gives is missing. The parts are in `verification/patterns-001`
of the test data.

## Patterns and mirrors of components

The classes `moLocalLPattern_c`, `moLocalCirPattern_c`, `moMirrorCompFeat_c`,
`moLocalSketchPattern_c`, `moLocalCurvePattern_c` and `moDerived…Pattern_c` of an assembly
repeat components. Here, too, a tag, a u16 number and the numbers of objects tell which
ones, but these are the object numbers of the components in the stream `Config-N`:

| Contents of a component | Meaning |
| --- | --- |
| Text, 4 zeros, 4 bytes, u32 | Name, flags and number of the `FeatureId` |
| u8 one, u8, 9 f64, 3 f64, f64 one | Placement: whether there is a rotation, the rotation and the translation in metres |
| Text, u16, u32 | The name again, number of the object, number of the pattern. The last one can have no meaning |
| `ffffffff`, u32, tag | Number of the pattern that has made the component |
| u32, u32, 9 zeros, u16 | Position in both directions and object number of the seed |
| or u32, u16, 8 zeros | The same with only one position |

If one of the numbers is that of another pattern, a second list behind the first one has
the components of that pattern instead. The skipped instances follow, as in a pattern of
features. They still have a component in `Config-N`, which is left out.

Each direction has its number and its distance or angle as dimensions. Then follow:

| Contents | Meaning |
| --- | --- |
| Reference, 6 f64 | Axis, line, edge, face or plane, with a point and the direction |
| u8 zero, u32 | Is reversed |
| The same reference again | |
| 3 zeros, u32, reference, dimension | Only linear: whether the direction ends at a reference, that reference, and the offset |
| u32, u32, 8 bytes, f64 | Only circular: whether each direction has equal spacing, and the whole angle, which is a full circle if not |
| f64, u32 | Only a second circular direction: whole angle, is symmetric |

No mark is known that tells whether the second direction of a linear pattern repeats only
the seeds. This follows from the positions of the instances.

A second direction of a circular pattern turns the other way. Its instances have zero as
second position, and those of the first one have none.

A mirror has the reference of its plane, and for each component a u32 with its
orientation. A mirror image has the wrong hand, so one or all axes of the reflected
component are reversed: 0 is z, 1 is x, 2 is y, 3 is all. At the end are a u32 with what
is mirrored (0 the center of mass, 1 the center of the bounding box, 2 the origin), two
zeros, and a list with the `FeatureId` of each component. Older files end before this list.

This was compared with the API of SolidWorks 2025 for 46 synthetic patterns and mirrors,
and with the placements of all their instances. The assemblies are in
`verification/component-patterns-001` of the test data.

## Features of assemblies

A cut or a hole of an assembly has an object `moAsmFeatData_c` with the components that
it can change: its scope. Behind them is whether the user has limited it, or whether it is
all components, also later ones, and whether the parts get the feature in their own files.
The object of a hole is behind the sketches and threads that the hole contains. A component is a path: the number of the component in the
assembly, then that in the subassembly, and so on. It is stored in place, or as the
number of an object that has the same path. `src/component_chain.h` lists the fields.

These numbers count all objects of `Contents/Config-N` and
`Contents/Config-N-ResolvedFeatures`. Not every object is known, so a number can fit
several paths. The differences between all numbers that are used then leave one of them.

The lists were compared with `IAssemblyDoc::GetFeatureScope` for 20 cuts in assemblies
made for this purpose. They agree, except that a file keeps a selected component that was
deleted. As in the API, a component in the list is not always changed: the cut may not
reach it.

Files of SolidWorks 2005 also have a flag for each component. In later files it is always
one. The faces of the changed bodies name their features, and no component of a cut with
the flag zero has a face of it. In a pattern, one has, so the flag is not used there. A
pattern can also have an empty list. It says nothing and is left out.

Of 133 cuts and holes in 20 assemblies, 131 can be read. The others are reported.

`Contents/Config-N-Attachment` has the bodies that these features have really changed, with
the component and the stream of the changed body. Behind them is a list of the states of
the body:

| Contents |
| --- |
| u32, number of states |
| for each: u32 number of the feature that made it, u32 number of the body |

The first state is that of the part and has `ffffffff` instead of a feature. A body with
only this state is not changed. `src/changed_bodies.cc` reads the table.

A feature that propagates to the parts is not in the table, because their files have the
change then. The table can be empty for a configuration that was not active when the file
was saved. The changes are absent in both cases, and reported in the second one. A feature
without a component in its scope changes nothing, whatever the table has.

In 5 assemblies made for this purpose, the table agrees with the number of faces of each
part in SolidWorks 2025. In 20 other ones, all 166 changes are in the scope of their
features, which has 752 more components.

## Sheet metal

The classes are `moTemplateSheetMetal_c` for the folder of the sheet metal,
`moSheetMetal_c` for each body, `moEdgeFlange_c`, `moHem_c`, `moSM3dBend_c` for sketched
bends, `moUnFold_c`, `moFold_c` and `moFlatPattern_c`. Sketches and bends
(`moOneBend_c`) are often stored inside such a feature, in either order. Its own fields
are behind the last of them. All but the last three classes begin with:

| Contents | Meaning |
| --- | --- |
| Dimension `D1` | Bend radius |
| u32 one, u8 | 0 table, 1 K-factor, 2 bend allowance, 3 bend deduction. In front of the next dimension |
| Dimension `D2` | K-factor |
| Dimension `D3` | Bend allowance or bend deduction |
| 58 or 62 bytes, four texts | |

The folder and the bodies continue with:

| Contents | Meaning |
| --- | --- |
| 26 zeros, u32, 8 zeros, f64 | Thickness, or -1 |
| u16 zero, or a dimension | Thickness again |
| u32 | Has a relief |
| Dimension `D6` or u16 zero | Ratio of the relief |
| u16 zero, u32 | Type of the relief: 0 rectangular, 1 tear, 2 obround |
| u32 zero, text, 16 zeros, u32, u32 | The last one is 1 for a body that uses the parameters of the folder |

Such a body has copies of the radius and the allowance, but its relief can be outdated.
The result then has the relief of the folder. If the folder has none, the relief of the
body counts. If a relief has a width and a depth instead of a ratio, they are only
stored in the flanges.

An edge flange has 8 zeros and two u32 that are 1 if it uses the allowance and the
radius of the body, and then the dimension `D6` with the offset of its position. In front
of the dimension `D7` with its length are:

| Contents | Meaning |
| --- | --- |
| u32 | The offset is reversed |
| f64 | Pi minus the angle |
| f64, f64, f64 | Ratio, width and depth of the relief |
| u32 | The relief has a ratio |
| u32 | The length is reversed |
| u32 | Position: 1 material inside, 2 material outside, 3 bend outside, 6 virtual sharp, 7 tangent |
| u32 | Type of the relief, as above |
| u32 | End: 0 length, 3 up to a vertex |
| 12 bytes | Zero, or the reference to the vertex with its place and 8 zeros |
| u32 | Start of the length: 0 inner virtual sharp, 1 outer virtual sharp, 2 tangent |
| u32, u32, u32 | Has an offset, rips the sheet, trims side bends |
| u32 | Uses the relief of the body |

They begin 50 or, in newer files, 54 bytes behind the last text of `D6`. A flange can have
no `D7`. Then 20 zeros and the number of edges follow. The user can have renamed `D7`.
Older flanges that use the radius and the allowance of the body can lack `D2` and `D3`.

The edges are behind it in a list like that of a [fillet](#edges-of-fillets-and-chamfers).
With several edges, the dimension `D8` has the gap between the flanges.

A mitered flange (`moSMMiteredFlange_c`) has the names `D2` and `D3` twice. The second
ones are its offsets. Behind the four texts are 8 zeros, two u32 like those of an edge
flange, and the reference to the sketch of its profile. Directly in front of the second
`D2` are:

| Contents | Meaning |
| --- | --- |
| f64 | Gap between the flanges of neighbouring edges |
| f64, f64, f64 | Ratio, width and depth of the relief |
| u32 | The relief has a ratio |
| u32 | 1 if it rips the sheet. 0 is not confirmed |
| u32 | Uses the relief of the body |
| u32 | Type of the relief, as above |
| u32, u32 | Unknown. The first one is always 2 |
| u32 | Position: 0 material inside, 1 material outside, 2 bend outside |
| u32 | Trims side bends |
| f64, f64 | Offsets at the start and at the end, same as the two dimensions |
| u32, u32 | Type of the relief and whether it has a ratio again. They can differ if the relief of the body is used |

Behind the second `D3` are the number of edges (u16) and a reference to each. An edge that
one of the bends inside the flange already has is only there as its number, which counts
the objects of the stream like those of [patterns](#patterns-and-mirrors). The others
follow the common fields of the reference. All 46 mitered flanges of other files have
these contents. In 9 of them, some edges are unreadable. The values agree with the API of
SolidWorks 2025 for 7 synthetic flanges in `verification/helices-001` of the test data.

A hem has the list of its edges in front of the dimensions `D7` with its length and `D8`
with its gap. Then follow the angle (f64), whether it is reversed, its type (1 open,
2 closed, 3 tear drop, 4 rolled) and its position (0 material inside, 1 bend outside), and
the dimension `D9` with the gap between hems. The API calls the position 1 inside, but
the sheet is only shortened for 0. A relief of its own is a `moReliefData_c` behind that.
Older hems lack `D2` and `D3`. Behind the last text of `D1` they have 15 or, in newer
files, 21 zeros, u32 one for the allowance of the body and 12 zeros. Hems without this one
are reported as unreadable.

A sketched bend has its angle (f64), whether it is reversed (u32) and the selected point
(3 f64) in front of a list of bends (u16 number, then a number for each) and the reference
to the fixed face. In front of the next reference are u32 zero, a flag, the position
(0 centerline, 1 material inside, 2 material outside, 3 bend outside) and u32 zero.

An unfold or a fold has the same list of bends and the reference to the fixed face. The
numbers count the objects of the stream as those of [patterns](#patterns-and-mirrors). A
flat pattern has the reference in its last part. It can be stored several times. The last
copy with a face counts, as the ones in front can have the face from before a change.

This was compared with the API of SolidWorks 2025 for 100 synthetic features. The parts
are in `verification/sheet-metal-001` of the test data. No bend table was part of that.
The number 0 follows from the order of the numbers of the API.

A closed corner (`moCornerFeat_c`) has the list of the faces to extend behind its
dimension `D1`, which is always 2.0. A reference without a known meaning is in front of it.
The list is a tag, a u16 number of faces and a reference to each. The list of the faces to
match follows, or 6 zeros. Then there are:

| Contents | Meaning |
| --- | --- |
| u32 | Type: 1 butt, 2 overlap, 3 underlap |
| f64, f64 | Gap and ratio |
| u32 | Bend region: 0 open, 1 closed. 3, 4 and 5 are unknown |
| u32, u32 | Unknown |
| u16 | Number of planes, which is that of the faces to extend |
| `moPlanarFaceGeom_c` for each | Six f64: a point and the normal |

These contents are only used if they fit at a single place. All 65 closed corners of other
files have them, 5 of them with an unknown bend region. Type, gap, ratio, bend region and
the faces to extend agree with the API of SolidWorks 2025 for 10 synthetic corners in
`verification/closed-corners-001` of the test data. The API does not tell the faces to
match. In other files, there are always as many as faces to extend, or none.

A rip (`moRip_c`) has the number of its edges (u16), and then for each of them:

| Contents | Meaning |
| --- | --- |
| `smRipEdgeDirEntry_c`, `moCompEdge_c` | The reference to the edge |
| u32, u16 zero | Direction: 0 current, 1 other, 2 both |

Directly behind the last one are an object, u16 one, u16 and the gap (f64). All 3 rips of
other files have these contents. The values agree with the API of SolidWorks 2025 for 4
synthetic rips in `verification/rips-001` of the test data.

Broken corners (`moBreakCornerFeat_c`) have:

| Contents | Meaning |
| --- | --- |
| Object, u16, references | Number of the selected faces, and the faces |
| Object, u16, references | The same for the edges |
| u32 | Type: 1 fillet, 2 chamfer. One file has 0, which is a fillet: the faces of the feature are cylinders with this radius |
| f64, dimension | Size |

Both lists are empty if the feature trims corners of the flat sheet. Then follow:

| Contents | Meaning |
| --- | --- |
| u32 | Only internal corners |
| Object, u16, references | Number of the corners, and an edge at each of them |
| u32 | Relief: 0 circular, 1 square. 2 is a bend waist by the API, but no file has it |
| f64, dimension | Size of the relief |

A cross break (`moCrossBreak_c`) has the reference to its face behind its sketch, the
number of the sketch and an object `moCrossBreakData_c`. This has u32 one, the angle (f64),
the radius (f64), an empty text and a u32 that is one if it is reversed.

All 3 features with broken corners and the only cross break of other files have these
contents. The values agree with the API of SolidWorks 2025 for 6 and 3 synthetic features
in `verification/wraps-and-corners-001` of the test data. The API does not tell the relief
and the edges of trimmed corners. The relief agrees with what the features were made with.

## Shells

A shell (`moShell_c`) has these contents behind its name:

| Contents | Meaning |
| --- | --- |
| At least 48 zeros, list of faces | The removed faces |
| Dimension `D1` | Thickness |
| u8 | Direction: 0 inward. 1 outward, or `ff` if the API has set it |
| List of faces | The faces with a thickness of their own |
| List of dimensions | Their thicknesses `D2`, `D3` and so on, in the same order. Older files have a u16 zero instead of an empty list |

A list is the tag of its class, the same for all three, and a u16 number of entries. A
face is a reference as at the end of an extrusion. A
removed face is no longer part of the body, but its steps tell which one it was.

This was compared with the API of SolidWorks 2025 for 7 synthetic shells. The parts are
in `verification/shells-001` of the test data.

## Helices

A helix or a spiral (`moHelix_c`) has these contents in front of its dimensions:

| Contents | Meaning |
| --- | --- |
| f64 | Start angle |
| u32 | 0 if it is reversed, which means inwards for a spiral |
| u32 | 1 if it is clockwise. Can be -1 if the API has changed it |
| f64, f64, f64 | Height, which is zero for a spiral, pitch and revolutions |
| f64 | Taper: positive outwards, negative inwards |
| f64 | Radius of the circle |
| 40 zeros, u8 | Has a variable pitch |

The dimensions have the same values: `D3` height, `D4` pitch, `D5` revolutions, `D6` taper
without its sign, and `D7` start angle. A spiral has no `D3`, and `D6` is only there with a
taper. With a variable pitch, there is only `D7`, and others have the values of each
region. Directly in front of the object that shows `D7` is a u32 with the definition:
0 pitch and revolutions, 1 height and revolutions, 2 height and pitch, 3 spiral.

These contents are only used if they fit to the dimensions at a single place. All helices
of other files have them. They agree with the API of SolidWorks 2025 for 14 synthetic
ones in `verification/helices-001` of the test data. One of these has a variable pitch.

## Curves through points

A curve through points (`moCurveInFile_c`) is mostly read from a file, but the part has all
of its points:

| Contents | Meaning |
| --- | --- |
| 16 bytes, u32, u32 | Mark of a body, its size and its compressed size |
| The compressed body | The computed curve |
| 8 zeros, u32, u16 zero | |
| Text | Path of the file |
| u32, three f64 for each | Number of points and the points |
| u16 zero, or a reference | The coordinate system of the points |

The bodies in other files show that these are the points of the curve: they begin and end
at the first and the last one. With a coordinate system, this is so after they have been
turned like it. The body can be from before a change of the coordinate system. The points
of 3 synthetic curves in `verification/rips-001` of the test data agree with the API of
SolidWorks 2025. None of them has a coordinate system, as the API does not set one. The
path is not returned, as it can have private names.

## Wraps

A wrapped sketch (`moEmboss_c`) has these contents behind its name or, if its sketch is
stored inside, behind the sketch:

| Contents | Meaning |
| --- | --- |
| Number of an object | The sketch. It counts the objects of the stream like those of [patterns](#patterns-and-mirrors) |
| u32 one, f64 | Thickness |
| u8 | Type: 0 emboss, 1 deboss, 2 scribe |
| 5 zeros, u16 zero or a reference | Pull direction |
| u16 zero or a dimension | The thickness. A scribe has none |
| u32, 8 zeros | It is reversed |
| u32, references | Number of faces, and the faces |
| u32, 10 zeros | Version, or zero in older files |
| u32, u32 | Method: 0 analytical, 1 spline surface. Accuracy of the mesh |

All 7 wraps of other files have these contents. The values agree with the API of
SolidWorks 2025 for 6 synthetic wraps in `verification/wraps-and-corners-001` of the test
data. The API does not tell the method, which agrees with what the wraps were made with.

## Form tools

A form tool (`moFormToolInstance_c`) has its sketches inside, directly behind its name:
in newer files one with the positions, whose plane is on the face, and then one that
tells how the tool is turned. Older files can have only the second one. Behind the
sketches is a copy of the document of the tool (`moFormTool_c`) with its own features.
This copy has the name of the file in these fields:

| Contents | Meaning |
| --- | --- |
| u16 zero, u32, two tags | Not known |
| Text | Path of the file. Only the name is returned, as the folders can have private names |
| Tag, text | The name again, without folder and extension |

The settings are behind this copy:

| Contents | Meaning |
| --- | --- |
| Text | Configuration of the tool |
| i32, 12 zeros, empty text | 0 for a linked tool, -1 for others |
| i32 | The feature has its own display settings |
| 3 i32, 12 zeros | The flat pattern shows the punch, the profile and the centre |
| 3 f64 | Where the user has clicked. This is not the place if the sketch was changed later |
| f64, 4 zeros | Angle, which is also a dimension of the second sketch |
| u16 | Not known |
| i32, i32 two | It is linked to the file |

The features of the tool are between the name of its file and these settings. They are not
returned, as they do not belong to the part. They can even have the same name and number
as one of its features.

Truth values are 1 or -1. Without its own display settings the three values have no
effect and are not returned. The values agree with the API of SolidWorks 2025 for 13
synthetic parts in `verification/form-tools-001` of the test data, one of them linked. In
these parts, the bodies have the shape of the tool at the points of the first sketch. Of
two other files, the older one has no name of the configuration and only 2 zeros instead
of 12. Its point and angle are zero although the tool is elsewhere, so its settings are
reported as missing. The transform in front of `moFormTool_c` can differ from the place of the tool.
Not read is the direction: reversing it with the API changed neither the fields nor the
bodies.

## Scales

A scale (`moScale_c`) has these contents behind its name, and nothing similar elsewhere:

| Contents | Meaning |
| --- | --- |
| 18 zeros, u32 | 1 if the factor is the same in all directions |
| f64, f64, f64 | The factors |
| u32 | Centre: 0 centroid |
| u16 zero, u16 | Number of bodies, which follow |

That 0 is the centroid follows from bodies of the same shape with different factors. The
point that stays in place is the same for all of them, and not the origin. It is also the
number of the centroid in the API. Other centres and factors were not seen.

## Sweeps and lofts

The options are behind the last reference of the feature, which ends with three times the
i32 -12345. Some older files do not have this mark. Then the options are only used if
their fields fit at a single place. The fields of a sweep (`moSweep_c`, `moSweepCut_c`)
are:

| Offset | Contents |
| --- | --- |
| 0 | u8, 1 if the path goes on along tangent edges |
| 1 | u8, 1 if the sweep is aligned with the end faces |
| 2 | u32 profile orientation: 0 follow path, 1 keep normal, 2 follow the first guide curve, 3 follow two guide curves, 8 twist along the path, 9 the same while keeping the normal |
| 6 | f64 1.0 |
| 14 | u8 keep tangency, u8 advanced smoothing |
| 16 | u32 tangency at the start, u32 at the end: 0 none, 1 along the path |
| 24 | 4 zeros and an unknown u32 |
| 32 | u8, 2 if smooth faces are not merged |
| 33 | u8, 1 if the sweep is thin, two f64 without a known meaning, u32 type of the wall |
| 54 | u32, 1 if the result is merged |
| 58 | u32 direction: 2 first, 3 second, 4 both, 0 or 1 if none was chosen |
| 62 | f64 twist angle, f64, 4 zeros, u8 1 if the twist is reversed |
| 83 | u8, 1 for a minimum twist |
| 84 | u32, 1 for a circular profile, and f64 its diameter |
| 96 | An object, seen with a direction vector, otherwise u16 zero |
| 100 | u8, 1 if there is no path alignment |

The last byte is zero in most files, also in those of older versions. The alignment is
then unknown, unless it is a minimum twist. This alone is not reported. Alignment with a
direction vector or with adjacent faces is not recognised.

The fields of a loft (`moBlend_c`, `moBlendCut_c`) are:

| Offset | Contents |
| --- | --- |
| 0 | 4 zeros |
| 4 | u8, 1 if the loft is closed |
| 5 | u8 keep tangency |
| 6 | u8 flags: 1 advanced smoothing, `10` influence of the guide curves up to the next sharp corner, `20` global, `40` up to the next edge. Without the latter three up to the next guide curve |
| 7 | f64 1.0 |
| 15 | u8 tangency at the start: 0 none, 1 normal to the profile, 2 direction vector, 3 adjacent faces; u8 1 if it is reversed, u16 zero |
| 19 | The same for the end |
| 23 | 4 zeros and a u32 zero. Some older files have other values. Then the tangency is unknown |
| 31 | f64 length of the tangency at the start, f64 at the end |
| 47 | u8, 1 if the loft is thin, two f64 without a known meaning, u32 type of the wall |
| 68 | u32, 1 if the result is merged |

The API calls a tangency reversed if this flag is 0. A loft whose ends have a direction
vector has other fields and is reported. The thicknesses of a wall are the dimensions
`D1` and `D2`. The diameter of a circular profile is also the dimension `D3` and the twist
angle `D4`. A value that contradicts its dimension is absent and reported.

This was compared with the API of SolidWorks 2025 for 62 synthetic sweeps and lofts.
The parts are in `verification/sweeps-and-lofts-001` and
`verification/sweep-options-001` of the test data.

## Simple holes

A simple hole (`moSketchHole`) is stored like an [extruded cut](#extrusions). The sketch
with its circle is inside of the hole, in front of the `moEndSpec_c`. Everything behind
the sketch belongs to the hole.

The diameter is that of the circle. It is absent if a dimension of the circle has another
value, which was found in an older file. The only length of the hole is its depth or the
offset from a surface. Its name is D1, or D2 in files where the sketch has D1. The angle
of the draft is D3.

This was compared with the API of SolidWorks 2025 for 10 synthetic holes. The part is in
`verification/simple-holes-001` of the test data.

## Operations on bodies

These features select whole bodies. A selected body is a reference with the faces that
it had, followed by zeros and

| Contents | Meaning |
| --- | --- |
| u32, u32 each | Number of ids and the ids. The first one is that of the body |
| `ffffffff`, 2 u32 | Files of older versions can have another number instead of the first one. For a deletion this is only read at the end of the stream, where the mode and 4 zeros follow |

The ids are those behind the list of the bodies that result from a feature. A feature
with several bodies and a different number of ids does not tell which one has which.

| Feature | Contents |
| --- | --- |
| `moCombineBodies_c` | The bodies are those that the feature changes, for a subtraction with the main body first. Behind the last one: u32, u32 zero, u32 operation: 0 add, 1 subtract, 2 common |
| `moDeleteBody_c` | u16 number of bodies, the bodies, u32 mode: 0 delete, 1 keep |
| `moMoveCopyBody_c` | The mates that place the bodies, u16 number of bodies, the bodies, the transform |

The transform has these fields:

| Offset | Contents |
| --- | --- |
| 0 | 9 f64: Rotation row by row, for a point as a row that is multiplied from the left. The library returns the one for a point as a column |
| 72 | 2 u32 |
| 80 | 3 f64: Translation behind the rotation |
| 104 | f64 one, 8 zeros |
| 120 | 3 f64: Centre of the rotation that the user has entered, 4 zeros |
| 148 | 3 f64: Angles about x, y and z in the order in which they are applied |
| 172 | 3 f64: Distances that the user has entered |
| 196 | u32 one for copies, u32 number of copies |

The first two fields are the whole movement, also if it comes from mates or an edge.
Some features with mates move nothing according to them. For selected bodies it is not
known whether that is the result of the mates, so this is reported.

A part that is inserted into another one (`moStock_c`) can have such a feature to put it
in its place. It comes directly behind the folders and threads of the inserted part. It
has no list of bodies: behind the class `moMoveCopyBodyData_c` are 14 zeros, u16 zero and
the transform. If mates give the place, the component that they move is stored as well,
with these fields:

| Contents | Meaning |
| --- | --- |
| 9 f64, 8 bytes, 3 f64 | Rotation and translation as above |
| f64 one, 8 zeros, u32 | |
| u32 1, 4, 16, 1, 1 | The same for all of them |

In all 10 cases in which the transform moves something and there is a component, both are
the same. Where only the component moves something, its place counts: in the one of 2 such
parts that could be exported, it puts the inserted body exactly where it is in the
result. If there is no component, this is reported as above. For a suppressed feature it
is the place that the part had last.

This was compared with the API of SolidWorks 2025 and with the places of the resulting
bodies for 11 synthetic features. The parts are in `verification/body-operations-001` of
the test data.

## Sketches

A sketch has a list of points and one or more lists of curves. The curves refer to
the points by their position in the list, counted from zero. The number of entries
(u32) is in front of each list. An entry starts with 64 bytes, or 56 in older files:

| Byte | Contents |
| --- | --- |
| -10 | u16, u32, u32 number, `ffffffff` for a deleted entry. Texts have no u16 |
| 0 | `ffff` and u16 `001f` or `0007`, or u32 1 in the oldest files |
| 4 | u8, i32 -1, u32, f32 -1, u32, u16 zero, 6 bytes |
| 29 | u16, 1 for normal curves, 0 for construction lines |
| 31 | f32 -1 |
| 35 | u16 zero, or an object if the entry is a copy of geometry outside of the sketch. All that follows is then moved |
| 37 | u16, bit 0 is set for deleted entries. Bit 2 is missing for helpers that SolidWorks does not show |
| 41 | u32 1, u16 zero, u8 1 and the name (text) if the user has renamed the entry, else 7 zeros. All that follows is then moved |
| 48 | f64 1, 8 zeros. The zeros are not in older files |

The object at byte 35 can bring its own feature with it. If that is a sketch, all its
lists are directly behind the entry, in the middle of the outer list.

A point continues with a u16 mask, x, y and z (f64, metres) and a u16 that is 1 for
points that the user has placed as such. z is missing if bit 4 of the mask is set. A
curve has these fields instead:

| Byte | Contents |
| --- | --- |
| 0 | u16 start, u16 end. Both are the same for closed curves |
| 4 | u32, f64 -1 |
| 16 | u16 0 for a line, or i32 1 (counterclockwise) or -1 for arcs and ellipses |
| 20 | Arcs and ellipses: u16 centre |
| 22 | Arcs: i32 -2. Ellipses: the ends of the axes (4 u16). Arcs of 3D sketches: u32 point, i32 -2 |

A parabola has at byte 16 the u32 position of its focus and of its apex, twice i32 -2,
f64 1 and f64 rho, which is 0.5. A conic has twice i32 -2, the u32 position of the
point at rho and of the vertex, f64 1 and f64 rho. The vertex is where the tangents of
the ends meet. The point divides the line from the middle of the ends to the vertex.

A spline continues at byte 16 with:

| Contents |
| --- |
| u16 kind (2, 36 and 3e hexadecimal have been seen), u16 zero, u16 order |
| object with the list of its points: u16 number, and for each a tag, u16 position, i32 -1, u32 zero |
| 86 bytes that are not understood |
| u32 number of knots, the knots (f64) |
| u32 number of poles, x, y and z of each (f64), u32 zero |
| only if the poles have weights: i32 -1, u32 1, u32 1 |
| u32 number of values, u32 2, or 3 in a 3D sketch, the start and the end of the curve (2 f64), the values (f64) |

The values are the weights, else the parameters of the points. The knots of a closed
curve continue on both sides of it. Some files have splines without knots and poles.
They are listed as unread.

A text continues at byte 16 with:

| Contents |
| --- |
| object `moDimText_c`: the text, x, y and z (f64) |
| u32 3 and u16 zero if it has the format of the document, else u32 1 and what follows |
| object `utCharFormat_c`: the font (text) |
| f64 height in metres, or -1 if the u32 behind it has the height in points |
| 12 bytes, f64, f64 factor of the width, 16 bytes, f64 factor of the spacing |

Behind the name of a sketch without a comment are 139 bytes, u8 1, 17 zeros, a tag and
the u32 number of points. If it is zero, the sketch is empty.

The features behind a body of sheet metal can be stored again for each such body, in the
state that the model had there. Bit 0 of the state behind the name is then set if that
state is in front of the feature. The state and the sketch are only taken from such a copy
if there is no other one.

Bit 31 of the u32 flags behind that state marks the current copy of a sketch. In all 111
cases in which something else also tells which of several different copies counts, and only
one has the bit, it was that one. If several have it, they must agree.

SolidWorks shows a sketch that several features use once for each of them, as
"Sketch1<2>". Such a further use has no geometry. Behind its name are 16 bytes, the text
with the comment, 55 bytes, a text, 60 bytes, u8 1, 13 zeros, the u32 use (1 for
"Sketch1<2>"), and the object number of the feature with the original. Its
`moContourChooser_c` follows directly. The library returns the geometry, placement and
constraints of the original, whose number is in `Sketch::original`. All 8 known ones lead
to the sketch with the matching name.

A flat pattern is followed by the sketch with its bend lines and the one with its frame.
Only the frame tells whether both are outdated. Of the other copies, the last one counts.
Its sketches are empty if the flat pattern was not calculated since the last change. If
there are only outdated copies and they contradict each other, the sketches are
unreadable. This was compared with the size of the frame in the cut list, and with the
bodies of parts that were saved with an active flat pattern.

The entries of slots
behind the curves are left out, because the curves are complete without them. A
further list of points belongs to another sketch, such as the one of a note.

The points of 3D sketches have a z and are in the coordinates of the part. The line
from the centre of an arc to its additional point is the normal, against which the
arc runs counterclockwise if its sense is 1.

The position of a plane sketch is stored behind the curves:

| Contents |
| --- |
| u32 number of the feature with the plane, u32 time, u16 mostly zero |
| u32, 3 for the front plane, 2 top, 1 right, else 0 |
| u8, 1 if a rotation follows |
| the rotation R (9 f64, row by row), if there is one |
| the translation t (3 f64), f64 1 |

A point s of the sketch is at R (s - t) in the part. Other objects have the same
fields. That of the sketch is followed by 3 zeros, a u32 from 1 to 8 and a small
negative i32, or else by a zero, u16 1, u8 and three f64. If neither is found, the
position is unknown. If the sketch is on a face in the front plane, all fields except for
the last f64 can be zero. This only counts if no other position is found.

Sketches inside of form tools and library features can have `ffffffff` instead of the number
of the feature, and then always the time 2592000. In the 13 parts with form tools in the test
data, such a sketch is at the first place of the tool and turned by its angle.

Another feature can be stored inside of the sketch, in front of these fields. The plane of
the sketch can then tell which position behind that feature is the right one. It is
stored with a point and the normal (3 f64 each), and then the transform from the u8 on, a
zero, four f64, 6 zeros, a u32 from 1 to 8 and an i32. In 757 of 769 sketches that have
both, they are the same. The others were moved within their plane. The plane alone is
therefore no proof, and only counts if the same position follows.

### Blocks

A block is stored inside of the sketch, in front of its own points and curves: first
`moSketchBlockInst_c` and then `moSketchBlockDef_c`, which has the same lists as a sketch.
Behind the points and curves of the sketch itself is a list with one `sgBlock`:

| Contents |
| --- |
| u32 1, u32 number of the feature `moSketchBlockInst_c` |
| class `sgBlock`, u32 0, u32 the same number, 64 bytes as in front of each curve |
| rotation (9 f64), u8 1, 7 zeros, translation (3 f64), f64 1, probably the scale |

A point of the block plus the translation is the point of the sketch. This was compared
with the bodies. No known block is rotated, so how the rotation is applied is unknown.
Such sketches are reported as unreadable, as are those with several blocks.

### Selected contours

Behind the 3 zeros, or behind the three f64, a further f64 and a zero, are:

| Contents |
| --- |
| u32 from 1 to 8, i32 -1, or less in older files |
| u32 zero, u32, u16 |
| no object if features use the whole sketch, or a `moContourChooser_c` |

The object has a u16 number of areas and the areas. Then follow u32 1, the number of an
object, two u32, a u16 number of `suObArray` objects and these objects. Each has a u16
number of `moSketchChain_c` objects and these objects. An area is what curves enclose, a
chain consists of whole curves. Both refer to a curve with the u32 that is 8 bytes in
front of its entry. This number is not the position in the list.

A chain has a u16 number of curves and their numbers. An area (`moOneContour_c`) has a
u16 number of edges and the edges, in their order around the area and then around its
holes. Each edge has a list of faces: the plane of the sketch, an empty entry, the curves
of the edges next to it and its own curve. The curves are stored like faces, with the
class `moSegmLeftTrimEdgeIdRep_c` or `moSegmRightTrimEdgeIdRep_c` and two u32: the number
of the curve and zero. Then follows a `moBBoxCenterData_c` with the centre and the
diagonal of the box around the area. It can be outdated and is not used.

This was compared with the API of SolidWorks 2025 for chains and areas of synthetic
parts, among them areas with holes and between crossing curves. In other parts, the
edges of 342 areas and chains of lines, arcs and circles form closed loops. The edges
of 7 others are parts of curves that cross each other. The fields were compared with
the notes of cadmpeg.

### Dimensions and relations

Behind the curves are lists of dimensions and then lists of relations. A dimension
has the class of its kind, such as `sgLLDist`, a u32 zero and a parameter as
described above. In front of the class is a u16 with the number of entries of the
list. It is only valid at the first entry. The others have zero, or sometimes 1, `8000` or
`ffff`, which is not understood. After the parameter come 16 zeros, or
17 bytes in files of SolidWorks 2025, and then a link. A parameter can have zero (u16)
instead of its name. All that have been found are outdated, but count as entries. The
parameter can also be the number (u16) of a shared one in `Contents/Config-N`, as
described for features. Its tolerance and its number follow directly. 409 new distances
between two points fit to these points. If the number is not known, the dimension is
listed as an unreadable one without name, unless it is outdated. A relation has no name:

| Contents |
| --- |
| u32 number of entries, only valid at the first entry of a list, 6 zeros |
| `ffffffff`, 16 zeros, or 17 in files of SolidWorks 2025 |
| the link |

The link says what is connected:

| Contents |
| --- |
| u32 type as in `swConstraintType_e` |
| u16 state: 2, 3 if the entry over defines the sketch, or 4 if it is not solved |
| u16, 1 if the entry is outdated. SolidWorks does not show it. Only these have the state 6 |
| Dimensions: u16, u16, which is 1 if 120 bytes with the plane of the dimension follow. Relations: 6 bytes |
| for each reference: tag, u16 position, `ffffffff` or another number for something in a block, u32 zero |

The class of a reference, such as `sgPointHandle`, `sgLineHandle` or `sgArcHandle`,
selects the list of the sketch and the position the entry in it. Copies of outside
geometry and deleted entries count, too. If the numbers of the lists do not match
what is found, neither dimensions nor relations are read. The value of type 41 is
twice the distance. A dimension only measures if the 14 zeros behind its parameter are
followed by the u16 1. In SolidWorks, 340 dimensions of 32 parts have the same state and
measure or not as read here. Only a distance from something to itself lacks this mark. It is
zero and the origin of ordinate dimensions. SolidWorks lists it and says that it is driven,
as for 3 of them in a sketch. They are returned in the same way. Offsets (types 16 and 47) have no references. Their value
is zero for most converted edges.

## Revolutions

A revolved boss or cut has an object `moRevEndSpec_c`:

| Byte | Contents |
| --- | --- |
| 0 | u32, 1 if it has a single direction |
| 4 | 8 zeros |
| 12 | u32, end condition as in `swEndConditions_e` |
| 16 | u32, end condition of the second direction. Only 0 has been seen, so all others count as unknown |
| 20 | 8 zeros, two f64 greater than zero and 8 zeros, or the reference to what the revolution reaches |

It is found in the same way as that of an extrusion. The direction is stored in
front of the reference `moLineRef_w` to the axis: a u32 that is 1 if the
direction is reversed, 3 zeros, an object or none, a u16 zero, a u32 that is not known
and a u32 that is 1 if a boss is merged with the bodies that it touches.

The reference to a line of a sketch contains, behind its common fields, the u32 number
of the sketch, the u32 time, a u16 tag, the u16 index of the line and a u32 0xffffffff.
Newer files have a u16 version and a u16 zero in front of them. The reference ends with
the line itself, directly in front of the `moRevEndSpec_c`:

| Size | Contents |
| --- | --- |
| 12 | Three times the i32 -12345 |
| 20 | u32 zero, u16 version or zero, 14 zeros |
| 4 | u32 0xffffffff, only in newer files |
| 16 | f64 start and f64 end on the line, seen from its origin |
| 48 | three f64 origin and three f64 direction, in the coordinates of the part |
| 1 | zero |

The reference to what the revolution reaches has the same fields as those of
[extrusions](#extrusions).

## Holes

The hole wizard stores the end condition in front of the names of the dimensions
of the hole:

| Contents |
| --- |
| at least 18 zeros, or 14 if a text is in front of them |
| u32, end condition as in `swEndConditions_e` |
| the reference to what the hole reaches: `moSingleFaceRef_w`, `moPointRef_w` or none |
| f64, a length |
| u32, 1 |
| two or more names in the language of SolidWorks, such as `Hole Dia.` |
| u32, shape |
| u32, category |
| u32, not known |
| texts with the standard, the type of the fastener and its size |
| five f64, parameters |
| text, two u32, two texts with the description and the thread, two u32, text, u32 |
| u32, number of entries with a u32 and a f64 each |
| 52 bytes, text, 32 bytes, two texts |
| u32, 1 for a slot |
| f64, distance between the centres of the ends of a slot |

The reference is searched backwards from the names, up to the last text. If there is
more than one candidate, the hole counts as unreadable. The reference has the same
fields as those of [extrusions](#extrusions). It can also be there if the hole does not
end at it.
The sketches, threads and alignment groups of a hole are stored inside it.

In an assembly, the components that the hole can change are in front of the end, see
[Features of assemblies](#features-of-assemblies). Their last two options are the first
8 of the 18 bytes and can be one. The reference has a `moChainComponent_c` with the
component behind its first tag. Newer files also keep a packed copy of the shape of the
face in it, which is not read. Nor is the reference to what a hole in an assembly
reaches: none of 60 ends at something.

The category is what the user chooses first in the hole wizard: 0 hole, 1 counterbore,
2 countersink, 3 straight tap, 4 tapered tap, 5 legacy, 7 counterbore slot,
8 countersink slot and 9 slot.

The shape tells which dimensions the profile sketch has. They are always in the same
order, whatever their names are: diameter, depth, then these parts:

| Shape | Parts, `*` with an angle of the drill at the end |
| --- | --- |
| 200 to 203 | counterbore; the same with a middle, a near, and both countersinks `*` |
| 210 to 217 | counterbore; the same with far; middle; middle, far; near; near, far; near, middle; near, middle, far |
| 220, 221 | none; near `*` |
| 230 to 233 | none; far; near; near, far |
| 223, 236, 237 | near countersink for the head, in 237 a far one, too, then the head clearance. In 223 the angle of the drill is in front of the clearance |
| 224, 234, 235 | the same without clearance, `*` in 224 |
| 240, 241 | thread; thread, near `*` |
| 243, 244 | none; near `*`. The thread is a cosmetic one |
| 254 to 257 | none; near; far; near, far. The thread is a cosmetic one |
| 260, 270 | tapered thread with diameter, angle and depth, `*` in 260 |
| 0, 2, 3, 5, 7, 8, 9 | Legacy holes with the values of `swWzdHoleTypes_e` |

A counterbore has a diameter and a depth, a countersink a diameter and an angle. The
near one is where the hole starts, the middle one below the head of the screw and the
far one where the hole leaves the body. Other shapes are reported as unknown. A hole
that is not blind still has a depth. SolidWorks calculated it, so it is not reported.

The head clearance is the first parameter of a counterbore and the third one of a
countersink. If it is not a dimension, the depth of the counterbore or the diameter of
the countersink already contains it.

The position sketch ends with the reference to the face where the hole starts. In front
of it is one to a plane with the feature `ffffffff`. If the sketch is on a reference
plane, there is only the reference to that plane.

In an assembly, the last reference is mostly to a face of a component. Its steps have the
numbers of the features that made it. These are features of the component, or cuts of the
assembly. Both documents count their features from one, so the number belongs to the
assembly only if the hole follows a feature with it that can change the component. If the
file has this number with two times, both have it, and the start is absent. The start of
58 of 60 holes can be read. For 38 of them, the feature was looked up in both documents.
The faces of 6 holes were compared with `ISketch::GetReferenceEntity` in SolidWorks 2025:
4 agree, and 2 with the same number in both documents are absent.

All dimensions of 55 holes in parts and 7 in assemblies agree with
`IWizardHoleFeatureData2` in SolidWorks 2025. In the other parts, the sketch lies in the start face for all holes of the configuration
that was saved.

## Cosmetic threads

A cosmetic thread, also one inside a hole, refers to an edge and then has a
`moCThreadData_c`:

| Contents |
| --- |
| u32 1, u32 zero or one, u32 zero. In some files zero, one and zero |
| u8, end as in `swCosmeticEndConditions_e` |
| f64, depth of the profile; f64, length; f64, a default length |
| u32, 1 if it is internal |
| f64, length of the cylinder |
| two points on the cylinder and twice the centre of the edge |
| direction from the edge along the axis; f64, radius of the edge |
| 48 bytes, u32, u32 number of copies and their transforms |
| further objects |
| standard, type and size as text, each with a u32 for the choice or `fffffffe` |
| an empty text; f64 pitch or zero; a point; u32 zero; the callout |

If the edge refers to a feature that is not stored before, such as a chamfer, this
feature is stored inside of the thread. The data then come behind it. They only count if
no other thread is in between and if they fit to the dimension D2.

A transform has u8 one and nine f64 of a rotation, or u8 zero without one, then a
translation, f64 scale and u8 zero. A point p becomes p·R + t. SolidWorks 2025 stores
the other places of a hole or a pattern as threads of their own instead, without any
text. Some files lack the fields between the last two texts, or
only the u32. Older ones have the callout instead of the empty text.

The radius is that of the cylinder in the body. It is the core of an internal and
the outside of an external thread; the profile leads to the other diameter. The
drawn one of both is also the dimension D2. If they contradict each other, the
thread counts as unreadable. `ThreadDesignation` returns the size, or the start of
the callout if it is a metric size with the same diameter.

The faces of the edge tell where a thread without a text comes from, in the same way as
those of [replaced edges](#edges-of-fillets-and-chamfers). Threads of the same hole
wizard hole belong together. In other holes, the steps behind that of a pattern or
mirror have to be those of a thread with a text. If side and diameters agree as well,
this thread is the `original` of the copy, and `ThreadDesignation` and `ThreadPitch`
return its values. If several with different designations are possible, there is no
original.

## Faces

Each face of a Parasolid body has the attribute `FACE_ID_2001` with a list of
numbers. A list consists of steps: kind, object number of the feature, time, zero
and up to three numbers that tell the faces of the feature apart. Patterns,
mirrors, shells and the like are followed by a step for the face that they repeat
or change. A merged face has several attributes.

In a derived part, the steps behind the derived one belong to the source part.
Their object numbers must not be looked up in the tree, because it can have other
features with the same numbers.
