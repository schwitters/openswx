# libopenswfeat

Reads the feature tree of SolidWorks parts. It needs `libopenswx` only.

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

`swx_features PART.SLDPRT...` prints the same as tab-separated text. With
`--faces` it also prints the features of each face. The environment variable
`SWX_FEATURES_FACES=1` does the same, and `--faces=0` overrides it.

`ReadFaceHistory` in `openswfeat/face_history.h` finds the features of a face. It
takes a list of `face_ids` from the `libopenparasolid` model of the part.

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
| Dimensions, sketches | Not read |
| Assemblies and drawings | Not supported |

Files of SolidWorks 2025 were compared with its API. Older files were only
checked for contradictions.

## Stored data

SolidWorks also writes an XML summary of the features. It is not used, because it
can disagree with the model. All data comes from these streams:

| Stream | Used for |
| --- | --- |
| `Contents/CMgrHdr2` | Names of the configurations, their order and numbers N |
| `Contents/Config-N-ResolvedFeatures` | Features of a configuration in the order of the tree, as they were last computed. Often missing for configurations that have never been active |
| `Contents/CnfgObjs` | A list for each configuration with the object number and state (1 = suppressed) |

A configuration can be changed while another one is active. Its features are then
outdated, but `CnfgObjs` is not, so its state wins. It does not list every
suppressed object. A missing entry therefore says nothing.

A feature consists of its class, an object with the name and its data:

| Bytes after the name | Contents |
| --- | --- |
| 0 | u32, 1 if it is below the rollback bar |
| 4 | u32, flags |
| 8 | u32, object number |
| 12 | u32, zero |
| 16 | Text, then u32 zero, u16, u16 number of inputs and the inputs |
| after the inputs | u32 zero, u16 with 1 if it is suppressed |

An input can be an object that is stored in place. Its size is not known, and
neither is then the place of the last field.

Only the first object of a class has the name of the class. The others have its
number. How the numbers are found is described in `src/feature_stream.cc`.

## Faces

Each face of a Parasolid body has the attribute `FACE_ID_2001` with a list of
numbers. A list consists of steps: kind, object number of the feature, time, zero
and up to three numbers that tell the faces of the feature apart. Patterns,
mirrors, shells and the like are followed by a step for the face that they repeat
or change. A merged face has several attributes.

In a derived part, the steps behind the derived one belong to the source part.
Their object numbers must not be looked up in the tree, because it can have other
features with the same numbers.
