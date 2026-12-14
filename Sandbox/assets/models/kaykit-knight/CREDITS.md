# KayKit Knight

Source: [KayKit Character Pack: Adventurers](https://github.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0), by Kay Lousberg. The original asset is licensed [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/).

Upstream file: `addons/kaykit_character_pack_adventures/Characters/gltf/Knight.glb`

Upstream SHA-256: `60428e3abc09ba83e595d256e3af8c5c976b46cdae599f0802fc82b4a3445168`

MyEngine exports the texture atlas to an external PNG, drops interchangeable weapons/shields, and retains Idle, Walking_A, Running_A, Jump_Start and Jump_Idle (under the names Idle, Walk, Run, Jump and Fall). Helmet, cape, skin weights and remaining motion tracks come from the original asset. See `Sandbox/tools/prepare-kaykit-knight.cjs`.

MyEngine also splits Jump_Land at source frame 6 (0.20 s, first boot contact): the approach is LandPrepare and the contact/recovery is Land.
