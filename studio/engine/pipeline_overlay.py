"""Scope the rendering and completed-load fixes to a Studio build of Godot 13c17c4d7."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

PATCH = "69d953389cf6d59b97753542831243a37968e4dc3262145acf4cdde30daff5d8"
LOADER_PATCH = "d1d3d2c8a9c8aa75cbf3cfd0552f82a05cd67988f5ea175b424a9bfe4e80adcc"
LOADER_BASE = "dce5426f82b8f3f2cde5fddee6c25b81ae8ae639cd5becf8ae41de801f872e03"
LOADER_FIXED = "3168c37d893f83d703b88fca06adb6e30c084eb066cb34ef7082d582e4fe97a4"
ALPHA_PATCH = "4be329640cf66f9f8563748a0f950364c203c5af47cb10e477ad80ac961d1e80"
MAC_FRAME_FILE = "core/os/os.cpp"
MAC_FRAME_PATCH = "2d18b42e1af4e5d2b88a98740870c7213e997c8cdd4d64510a10c69ff04fb2cf"
MAC_FRAME_BASE = "1a72bd73b22ee849a9d696c48a8d69a3b8f7ca0e3642f381ad6c0495ac268a85"
MAC_FRAME_FIXED = "c5e57674d796bbda9da121c8d6f5883a1e34b943fa439e810b11bebb09f74d4d"
PREPASS_PATCH = "fdce73d72f1c7e6b7e24974e3144496a054353bc8f4912618d414ed70189d56b"
PLACEHOLDER_PATCH = "deafa0fbaf4f050c12960a6c3e49814bd3f62bdc04b58a281bba8f297d9d86c7"
PLACEHOLDER_FILE = "scene/resources/texture_rd.cpp"
PLACEHOLDER_BASE = "b0d2e9fc6efc1115a95b6d56832a2d010946988ceda2432490400f3818583f92"
PLACEHOLDER_FIXED = "ee8c5de9cf8155d0d788468c5bbcfb4eaa0fdd6eac849d59b52e65bc196bc83d"
# Texture uploads queue a copy of their Image, not the caller's own (a font atlas still being written): godotengine/godot#122206
GLYPH_PATCH = "9373c54d382bba86f84e4ee6e0dca65df2d63500b68386e5e254a7f4d8101703"
GLYPH_FILE = "servers/rendering/rendering_server_default.h"
GLYPH_BASE = "fe650c7111a8de28ecde206e69c981fb997537ae7dcb8baa909627d740e868fa"
GLYPH_FIXED = "76eba55750a25f0de21718f681e6c9251b2fed740cc3a586a266f1a7fbcff83c"
MOTION_FILE = "servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp"
MOTION_FIXED = "0279c49d7d2d54bb459ce3717403d79a7aad676d029de459b28537262072436c"
PREPASS_FILE = "servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp"
PREPASS_PINS = {
    "base": ('94496cb58faca2faf4683e9cf27db1cce3383750151cc67163b467454be818c3', '29a0551115c26537cf3d6a9b0acccd06674aa17368f2b411d2c181e2a65d9c67'),
    "pi": ('fe08c79b79c8f8b0470c71cc456f7097c95bfdb44a81e3c4d58cfca860dd5f39', '948f1ab72311c9537c28bcdbeb95a9a2bd96707e94bb9e66367eb2f29871359f'),
}
ALPHA_FILES = ("servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp",
               "servers/rendering/renderer_viewport.cpp")
ALPHA_BASE = ('c6f332420cb9c14c5c54e1a367e19398652e97d1acef26068887515654d33075', '7d081236f1c6bdd9c872c37ef2fcb850e573f1e4b4d9bbf4ceb750484dce8e29')
ALPHA_PI = ('c53ad7b80a3547544ae3f2abd7e4433da4f169068bf07839140b797f93f9af3c', '9866088b771680ab185fd7123bd71fbf23a94f706577f0e3880f0407bcb2124a')
ALPHA_PLAIN = ('c6f332420cb9c14c5c54e1a367e19398652e97d1acef26068887515654d33075', '2ee32cc744d2a78cd9b34e0e4f30a8ef55de04674546a38bb39e7debb5d62b07')
ALPHA_FIXED = ('c53ad7b80a3547544ae3f2abd7e4433da4f169068bf07839140b797f93f9af3c', 'c8fc44665f1c6f225275fb546676f2755fa50a10936fbb3517f9bff55ba1314e')
GRAPH_FILES = (
    'drivers/vulkan/rendering_device_driver_vulkan.h',
    'servers/rendering/renderer_rd/effects/metal_fx.cpp',
    'servers/rendering/renderer_rd/effects/metal_fx.h',
    'servers/rendering/rendering_device.h',
    'servers/rendering/rendering_device_driver.h',
    'main/main.cpp',
    'servers/rendering/rendering_device_graph.cpp',
    'servers/rendering/renderer_rd/one_frame.h',
    'servers/rendering/renderer_rd/one_mode.h',
    'servers/rendering/renderer_rd/effects/ss_effects.h',
    'servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h',
    'servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.cpp',
    'servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.h',
    'servers/rendering/rendering_server_default.cpp',
)
GRAPH_BASE = ('b1d2cdc81fbdbe2815f99f4afe27f755e9d7eb339cfb96db7934e7dd86f220ee', 'c99eca75f88110005cfe0f485c00bfc4d31e41210bbc9c86a2a652215534dab5', 'c0f0952efc1b092f8f735170ee4ec0983fa44fc5012d282d88eaba285fed0a2e', '4411a08951d3014da9ad20a8fe511fe2e2846b25f80204f59236056b3c757147', '0715b56ec1d6d0f4b90696a538238b598f0b64de0dbb56c1be22cfe10713a7de', '883c4aab20f23d1e92a213dc98c27fc492711785fe81ccfed010620c7bf4608e', '331f32e86f39fb6b682e8d52a415c85bdcfdba72fbe0a61670d16d381ee6e87a', '2ed20023c864bde58340aed7b87274da83c9fe28be4bfeb17e98b083921b491e', '4345370df02b34e34d764261302007ede261ebd7b83feeaa08953e089b11354a', 'eb8a535bdd74a71440a3ac004284a436e6b7186f64ea68a44b0ddbf8d5e324c9', '3147526ad0329ead45f5ca73b48cac473569cc6253ffa1c06d818f93370cc55b', 'f82a6aad38c802f72f45e864ae78590b2bcf990334a78835aad0563963c63ae0', '4d92402eb4da27f32b56ceb32be37fd387e0fd10dca63d46af48d669cdf6e6c3', '6a9d01da7c8a8b99acdcddfd0de4f88befd75803338132e3a7531df6d8d8cb71')
GRAPH_FIXED = ('6b8b8449df0e39a3adcc245d0880497d59550c46b5d7b55b74d8b66ed9fdb720', 'b97fbf68a5525d7fb6dc3ddcd107144a1b94cc847029f59354de3660e0400b97', 'c0f0952efc1b092f8f735170ee4ec0983fa44fc5012d282d88eaba285fed0a2e', 'd7772e890a5893acaf4b2d9f4f67f63e5ccfdb122802cd314d85a56035f3e806', 'f961362a198e44b7fa18cca5b6d32e5440796668f7983e93ead54f1061c51608', '8a4e7c1021a7c9c2067cfffe78bd8d629f631f4785479e188786be5863b668ab', '9e2a73f24743164765f95a9fbc3b62b67529282e5d1d6e5674ef35e8cb22ea36', '9501e5ecb441a3a9723dfff443196a8d3018ac220b90bcdf1444f6cbac0ec160', 'f645d70c63d5c5607077cd24fdd0dc2b484f90850b098044f667672267b79b03', 'a10a9a943b7a876809aa1fa444d2ea2f0251c12fa1e37034066da6f142e7b2c3', 'b0eafc75be0231237704830598106bb812fbbc36aa71d7bb42088e2144bac098', '879f024c09110b9f154769b8d4006e0954ac038daddce9802c1800f867de144d', 'df8dd13ac9cea51a2425755b8c54dee6cbee0ed10a3f09a58b34fede4f8db10f', '2c81d9086e84350e261ffecb72fbf9d5a5317c55f69f65ec8b53f4f4428ad13f')
FILES = ('drivers/vulkan/rendering_device_driver_vulkan.cpp', 'servers/rendering/rendering_device.cpp') + GRAPH_FILES + ('core/io/resource_loader.cpp',)
PINS = {
    "base": (('7b84e1f82c8cab12217153eb04af89c7792f78d040c0552ba1769e7230d1d668', '375c48c52e445840178090110437fe5fa36ecb354263985985260c353fd97d28') + GRAPH_BASE, ('4ec2978ae97abf73671dcebabaa6e4411d409d59f06522f431a4c2cd4c7a7616', '7862c00021b5e879a540616a28bfe7aa44596cf30c9d6b72e858be5d8724c7c6') + GRAPH_FIXED),
    "windows": (('15436106ea569a854f35e6fe74f701417907dae7a8c5338f5412830426ab6bb3', '375c48c52e445840178090110437fe5fa36ecb354263985985260c353fd97d28') + GRAPH_BASE, ('f36947ea45b5214c2e3c3214493151d80b8d776ecb0a25c2e794a6dbb68a1ead', '7862c00021b5e879a540616a28bfe7aa44596cf30c9d6b72e858be5d8724c7c6') + GRAPH_FIXED),
    "pi": (('bdfdbf10e304b7c36e3dcead648ba200c1d7a79bc7680f46b56b8b76a73b03b3', '1a06882a05482252eaf551ce6dad27b6523131764e6d5eca78614b3b4fbc72f0') + GRAPH_BASE, ('9e3eab73317698e571beb7c4fe02cf5d343586d0ea2e8ab4d52209dbacf5cbd5', 'b797aacbaa8fca5b82fcf46d0a6ab56b6afd5f078ea4352d1d03b3a1d61d5281') + GRAPH_FIXED),
}


def check(ok, what):
    if not ok:
        raise SystemExit("Refusing pipeline cache overlay: " + what)


COPY_PATCH = "016cdd85dd77de710822516ef6c0cc81d2c9d4fd1e4c2a9af6288d62239633bf"
COPY_FILES = ("servers/rendering/renderer_rd/renderer_scene_render_rd.cpp", "servers/rendering/renderer_rd/renderer_scene_render_rd.h")
COPY_BASE = ("f1a80117af469e56b360868073259f9b3414e5e3760d54abb7300dd0b64a474b", "b8ebda45ca01595f722a1be61dec225a5f9080714855e882be0e47762cffc12e")
SHADOW_PATCH = "8cb7b4e6761ae5f1d9283ed601eae595a5a73d20b69881f81ccc962a12886511"
EFFECT_PATCH = "6d93a21892bab292081fd11adf50b34cfac1c4831d6876cd0336acc340c47372"
COPY_FILES += (
    "servers/rendering/rendering_device_graph.h",
    "servers/rendering/renderer_rd/environment/fog.h",
    "servers/rendering/renderer_rd/environment/fog.cpp",
    "servers/rendering/renderer_rd/effects/ss_effects.cpp",
)
COPY_BASE += (
    "f991486c113048ff3193f3a86e96a7c8692cd3ef8db8973c80e5aca099c70f68",
    "cc5b683b7bfef3737ec35c9e25f0f3720ee93fbd26edd51fd4491bbf25e3ab5d",
    "b650304ea0daf1d78d85260f9e0366fe7b014bed8b9190674e0acdb34ed5e5eb",
    "fabfeeddea7437d2eb36c27b1dd56caa56d90e226c7eb08a0865fd1f49f37645",
)
COPY_FILES += ("drivers/metal/rendering_shader_container_metal.cpp",)
COPY_BASE += ("02e28ad1ec71957bdb376759fd930a5e03330fa6473245b4cd56a684499a9376",)
PRESENT_PATCH = "c61e67e06f1826044562b72dcadc84e95ea36d5a11059b84d1725da67f90ea73"
PRESENT_RD = "372d912151cb07b9d18bad1bbc83b18ad0b24d390a3be4cb0ce8b13b76602fce"
COMPILER_FILES = ("servers/rendering/shader_compiler.cpp", "servers/rendering/shader_compiler.h")
COMPILER_BASE = ("2042778f20a387c9d168c135602a6a28cf2ed5ee04ac79d25b59b6d1fdaeee34", "1a5a8afd97684c31f9c9c01a7ca3341b5c7317c18f2cf6a471124dddbbe70e03")
COMPILER_FIXED = ("41e5225c086a95c6f179c0c77e4009e031b58cd876893d39b80c7bcc6bbf3cf8", "90c31b0763e8388d392fe17c74b5149e1db24e6ae15c7b9efe6797ee6b045a62")
SCREEN_DIGESTS = {
    "879f024c09110b9f154769b8d4006e0954ac038daddce9802c1800f867de144d": "8332f60badfd2d0fc53eb3988fcd51123f918648aa38fcefab2824522bed6289",
    "b0eafc75be0231237704830598106bb812fbbc36aa71d7bb42088e2144bac098": "9e8b4616f4f911cc4997fd9e2cfd7c56d22587c55231cd6b450a19fbae3e8144",
    "56ac0153f4ed0fbd6495f51b875de365d136caa958b4f6f63dd35ab0aa7fd09b": "3b7359370b6364df61449d819401f3dc88cc7e621a5230223248e71643b02f10",
    "e7c7266ffd2c83fa763af45dfd6721a509f8a31f790991b6d577663bcc5686ce": "7cddeb77dbe8cabe0e66033b18fee81562091aa188dc297792bcb5c904c14028",
    "a6a16b32f7feb1c027a2cf3d9be4120920fe2c05594aa52ab63e63c21ba0b4af": "cbafd27713ed997d6e7019094bac06711ad5b869ab15acbb721370ed7b285eb7",
}
CLUSTER_FILE = "servers/rendering/renderer_rd/cluster_builder_rd.cpp"
CLUSTER_BASE = "d5247dccd61841500c77b474a2e4733430b1805b64dd032d3b57afb9d775cad5"
CLUSTER_FIXED = "3dae612e0e017afd36fa70ff8f6db50335ad4fdfa3000d876550606211d66bca"
PRESENT_FILE = "servers/rendering/renderer_rd/renderer_compositor_rd.cpp"
PRESENT_BASE = "17ec4d01fed259a298f02cddecfbae404c1d050ff6eb7926cb79e14ba4722143"
PRESENT_FIXED = "434b7bb66463c8f57c5743ea1ce66ad3325e5785758eb769c7fc4e8952279057"
PRESENT_DRIVER = "dee1b50fe9ff6f5bd2d745fbc95d91f86c28129a0b120ebb95e52886cff19385"
PRESENT_HEADER = "5f37a02bad17255bf34a1efe055ad9c73fdf52cf43cc4c2515870b0dc43d18a2"
GATHER_PATCH = "ff14f610a9710ff188799988385766e8eb9bf0fb98643aa9700f104830a7a5e1"
COPY_FILES += (
    "servers/rendering/renderer_rd/shaders/effects/ssil.glsl",
    "servers/rendering/renderer_rd/shaders/effects/ssao.glsl",
)
COPY_BASE += (
    "969d18b94aacb607117fedc7e620e4dc8f4935f5def7853f283bb9bea1682ec2",
    "0e5323dfc91b91d43186fbb5101d309215b5220fab2db658ce31af23e382a3b8",
)
COPY_DIGESTS = {
    "969d18b94aacb607117fedc7e620e4dc8f4935f5def7853f283bb9bea1682ec2": "f022207512a66d87253c040d7e2bab3e22a9a6bca42f3ba63e2d4eb6d0d80aee",
    "0e5323dfc91b91d43186fbb5101d309215b5220fab2db658ce31af23e382a3b8": "4363b822b2628e1fcaa29e8cca699edea060b063b40eeb767278cce607d4eff8",
    "4ec2978ae97abf73671dcebabaa6e4411d409d59f06522f431a4c2cd4c7a7616": "90d5b4b17354acf0ba42841cc0e796e675678fe7aa9759c60c08cba6a2292c81",
    "02e28ad1ec71957bdb376759fd930a5e03330fa6473245b4cd56a684499a9376": "7d0f206852f00427eb4ede87c48da382eac564bf5f2c5f56356c8546965a8127",
    "9e3eab73317698e571beb7c4fe02cf5d343586d0ea2e8ab4d52209dbacf5cbd5": "fe119e437e9154c5c6d5d00f853dd6ee5c4550cedf7fb93f65249e50aadbffb9",
    "f36947ea45b5214c2e3c3214493151d80b8d776ecb0a25c2e794a6dbb68a1ead": "8f2832f6cb5fccac959d2c786fcd2a666b9b2a48a4ba69daedc25b1533b0388f",
    "f991486c113048ff3193f3a86e96a7c8692cd3ef8db8973c80e5aca099c70f68": "17330611f352fef3787137d53b1f898db48c15d651777e07c54e91b8ac728001",
    "cc5b683b7bfef3737ec35c9e25f0f3720ee93fbd26edd51fd4491bbf25e3ab5d": "d2be5b150deec539e4be1cc4e5dee3dd2055589a8984096d7be5a6699d36a486",
    "b650304ea0daf1d78d85260f9e0366fe7b014bed8b9190674e0acdb34ed5e5eb": "a269cae57055d2436b8218846d991694c3b840a47d6d1861566ed9db923ad816",
    "fabfeeddea7437d2eb36c27b1dd56caa56d90e226c7eb08a0865fd1f49f37645": "ef339c27e5cd69094dc563d830f7e7d8bb715bf69a7752aee61d3268235cf6ec",
    "7862c00021b5e879a540616a28bfe7aa44596cf30c9d6b72e858be5d8724c7c6": "89f9630e0571274b2620490e9c69ab8a1ac48b653b986498c12081edeb32e6b2",
    "948f1ab72311c9537c28bcdbeb95a9a2bd96707e94bb9e66367eb2f29871359f": "6bb6f63da815e08979622ffd23783c0c877b23ba7b2e5b9252f8449bad83bb39",
    "29a0551115c26537cf3d6a9b0acccd06674aa17368f2b411d2c181e2a65d9c67": "56ac0153f4ed0fbd6495f51b875de365d136caa958b4f6f63dd35ab0aa7fd09b",
    "9501e5ecb441a3a9723dfff443196a8d3018ac220b90bcdf1444f6cbac0ec160": "d8a540dc671b2ebe0fb3edd906b95c38c668cc9fc162a3829d1d39ec1224db4f",
    "9e2a73f24743164765f95a9fbc3b62b67529282e5d1d6e5674ef35e8cb22ea36": "8cedea53ce309cab6b019d3d51b84344a4e7af3674d913faa0e35f35e618fd1c",
    "b797aacbaa8fca5b82fcf46d0a6ab56b6afd5f078ea4352d1d03b3a1d61d5281": "4251563e2479c80226048a50cdbd77bb43a6db8e8ea1f909b66f1cfdffc3e4ff",
    "b8ebda45ca01595f722a1be61dec225a5f9080714855e882be0e47762cffc12e": "e7c7266ffd2c83fa763af45dfd6721a509f8a31f790991b6d577663bcc5686ce",
    "c53ad7b80a3547544ae3f2abd7e4433da4f169068bf07839140b797f93f9af3c": "e07898eb483379c47e31c8ee1c8010d22d18eb3a993633e02d398fb5258c12a9",
    "c6f332420cb9c14c5c54e1a367e19398652e97d1acef26068887515654d33075": "593848520fd6b92a4ee35fe8ce6ee7380ff2aca6f85ab067c1d0f33056a227f0",
    "d7772e890a5893acaf4b2d9f4f67f63e5ccfdb122802cd314d85a56035f3e806": "6f267471f1c68b00384c6836a6ea9414eafb3f0abffe3451f130a0c16d1ff86a",
    "f1a80117af469e56b360868073259f9b3414e5e3760d54abb7300dd0b64a474b": "a6a16b32f7feb1c027a2cf3d9be4120920fe2c05594aa52ab63e63c21ba0b4af",
}


# SGSR 1 (Snapdragon Game Super Resolution, a spatial 3D scaling mode) goes on last, over every other delta.
SGSR_PATCH = "ce9fec821f56968470e3a34968da78c80cd33a8a249c2e161ffacd9d7e87598b"
SGSR_FILES = (
    "COPYRIGHT.txt",
    "doc/classes/ProjectSettings.xml",
    "doc/classes/RenderingServer.xml",
    "doc/classes/Viewport.xml",
    "scene/main/viewport.cpp",
    "scene/main/viewport.h",
    "servers/rendering/rendering_server.cpp",
    "servers/rendering/rendering_server_enums.h",
    "thirdparty/README.md",
)
SGSR_BASE = (
    "d80d216c8d07adefe0acd3016830bf484de39841e7e41efd9e495c33744278f1",
    "6944f7207720c2a12711cf3bdce523f582c46e65c520a51d51312920ae319838",
    "785a5118afde11b6798a0390fb23b5ba9f4666dc8c88ae02e49932ec903d616c",
    "4d35797c4bd3427d7b3fb5896ce0a9c62946f013f4e0711e1e86eb5d614c3983",
    "b45dd170444127bc45ceccfc16b86e451c1a40c49b939f32d3ce2f144eda4771",
    "6065de32b6f722ef0f9a1b70a39b7b1dc1a6c07c769a1f9c28e4f7fb61933977",
    "4775ab8ebaa781d20b7be231510aa47e4a2dc9f27263569004d598914c9a5882",
    "ec72290b2a25b99640f5c72c7fb97562609a73355863231780037e5584f362d1",
    "b8b450a1765e3174019e15ec4dfc606b0e5f2e384533901d0f5d5b6b5bfde0c9",
)
SGSR_FIXED = (
    "74dce0257f83f6d85126457e2a9849f656510a3836b51967cd9bc69ada46e666",
    "5ecc907a6c3bc1240608719eca52067da7419fcc8a34c1eddffaa1e3ea62e02c",
    "ca58e80de2753569bc67389151b63555502cf9b924879dbcfeac1314b41f7903",
    "21cea62efa01502dce1f653bb3056c1a470e52ce99579f6d59e3c37736abe46a",
    "c40a29042855a3af39e910c0934aeea898f81efb02c76b8fc14da4b8c5b1b621",
    "47a86546d6825c44e6042108186716ea59635a7f053806a6991c389c913460cf",
    "151bb176b972c70e334930ecc0011fc7824b0da9c829be5594c18057dd9bd392",
    "9040e00447b72e3fb367e4e94f8436941e266eb2d1c1c5830d0b0afdf80bb875",
    "fdbabee41f659330e928b2c69ecf2aa8ff2e8e9749c22fa6312b55a064e1df97",
)
# Files the patch adds: absent before apply, removed again by restore.
SGSR_NEW = (
    ("servers/rendering/renderer_rd/effects/sgsr.cpp", "68dc54ed448cdf63207215812faabde8e605d115749adc465cc4252cb4c352c2"),
    ("servers/rendering/renderer_rd/effects/sgsr.h", "7cdadfe99e5432b05895b7c709c51ac84090863aeda47bdf679c72812ecf40d7"),
    ("servers/rendering/renderer_rd/shaders/effects/sgsr1_inc.glsl", "43238eb465643c0589209bac7eb210d17da598976a77bcba996cc480a5c7d59d"),
    ("servers/rendering/renderer_rd/shaders/effects/sgsr1_upscale.glsl", "296abb1e48efc5f4db8757eff0e5ab569f23e4f50d2e351fd7fd54c9261966c0"),
    ("servers/rendering/renderer_rd/shaders/effects/sgsr1_upscale_raster.glsl", "7ce5fac2474a2c24fcac99c31b2333014720e5712448fadfe572d8b61cc749a2"),
    ("thirdparty/snapdragon-gsr/LICENSE", "bc496633d3db8c6ca1362216ec382d361b69c7d5518acd6bbfd91503febfb3ef"),
)
# Folders the patch adds. Restore removes them when they are empty again.
SGSR_DIRS = ("thirdparty/snapdragon-gsr",)
# The scene renderer and viewport are already overlaid: map each platform's overlaid digest to its SGSR digest.
SGSR_DIGESTS = {
    "a6a16b32f7feb1c027a2cf3d9be4120920fe2c05594aa52ab63e63c21ba0b4af": "8b9ec3567e69e496062976e51d10264acbfcf77fdd4489b54cfcce11ca7cc5e4",
    "e7c7266ffd2c83fa763af45dfd6721a509f8a31f790991b6d577663bcc5686ce": "88d262af089a2afe7087275b5aaa25b75b661ac6f43cf85ad19d16b24bf36cf1",
    "cbafd27713ed997d6e7019094bac06711ad5b869ab15acbb721370ed7b285eb7": "8f2c57443eb75a2dfcd842cb04d42db86d23bef98c9719d1f5a4f7678f34c705",
    "7cddeb77dbe8cabe0e66033b18fee81562091aa188dc297792bcb5c904c14028": "d78f7a522ae275eaaf846bc22f9946392edb7fc74b87ab565c719198e5fa9651",
    "2ee32cc744d2a78cd9b34e0e4f30a8ef55de04674546a38bb39e7debb5d62b07": "4162d795a2b8b02d4f89bd9b3a4203e713661e824dd9a7d3ff30e065dd3912c0",
    "c8fc44665f1c6f225275fb546676f2755fa50a10936fbb3517f9bff55ba1314e": "81b5eca39bc81d39130bbf48c1890907f1f9270ca3cfb0c863aac52562ef0f9e",
}

# TAA writes the colour buffer from a compute shader, so it needs storage-capable render buffers. The One renderer's
# lean mode (the Pi) and Mobile have none: there TAA stays off instead of failing every frame. Goes on after SGSR.
LEAN_TAA_PATCH = "fa4427d6b5516088372645d7e96d50f89847f73baa5484efae4023dddcb44e44"
# Scene buffers and viewport after SGSR, with matching resolve and jitter guards.
LEAN_TAA_DIGESTS = {
    "81b5eca39bc81d39130bbf48c1890907f1f9270ca3cfb0c863aac52562ef0f9e": "54f2b26f9e579838277cc28b6aa7ba35de9dcf7a10f9a5e9ccdb1af5d1120a6a",
    "4162d795a2b8b02d4f89bd9b3a4203e713661e824dd9a7d3ff30e065dd3912c0": "2c213c2ef94ca1b2bf459d75c228e843bd8f3ea6f38cf7e3b279b19f1dfe708b",
    "593848520fd6b92a4ee35fe8ce6ee7380ff2aca6f85ab067c1d0f33056a227f0": "f9f693658831a5d9f6fb224d7b592344823265824f354a1ae9d367cbd449ea18",
    "e07898eb483379c47e31c8ee1c8010d22d18eb3a993633e02d398fb5258c12a9": "d2f311af29b232d571cb6ffac06ab3fd2cca4e5b3e8dea62e8125a17ab9117cb",
}


def copy_digests(digests):
    return tuple(COPY_DIGESTS.get(digest, digest) for digest in digests)


def change(action, platform):
    key = platform if platform in ("pi", "windows") else "base"
    check(action in ("apply", "restore"), "unknown action")
    reverse = action == "restore"
    # Validate and restore the common loader change together with each platform's PSO inputs.
    base, fixed = PINS[key]
    states = (base + (LOADER_BASE,), fixed + (LOADER_FIXED,))
    previous, expected = states[::-1] if reverse else states
    patch = Path(__file__).with_name("pipeline_cache.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(patch).hexdigest() == PATCH, "patch digest")
    loader = Path(__file__).with_name("same-worker.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(loader).hexdigest() == LOADER_PATCH, "loader patch digest")
    patch += loader
    prepass = Path(__file__).with_name("streaming-prepass.patch").read_bytes()
    check(hashlib.sha256(prepass).hexdigest() == PREPASS_PATCH, "streaming prepass and depth resolve digest")
    patch += prepass
    files = FILES + (PREPASS_FILE,)
    src, dst = PREPASS_PINS["pi" if key == "pi" else "base"]
    previous += (dst if reverse else src,)
    expected += (src if reverse else dst,)
    placeholder = Path(__file__).with_name("texture-placeholder.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(placeholder).hexdigest() == PLACEHOLDER_PATCH, "texture placeholder digest")
    patch += placeholder
    files += (PLACEHOLDER_FILE,)
    previous += (PLACEHOLDER_FIXED if reverse else PLACEHOLDER_BASE,)
    expected += (PLACEHOLDER_BASE if reverse else PLACEHOLDER_FIXED,)
    glyphs = Path(__file__).with_name("glyph-atlas.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(glyphs).hexdigest() == GLYPH_PATCH, "glyph atlas digest")
    patch += glyphs
    files += (GLYPH_FILE,)
    previous += (GLYPH_FIXED if reverse else GLYPH_BASE,)
    expected += (GLYPH_BASE if reverse else GLYPH_FIXED,)
    # The pinned fork includes the MultiMesh fix. Check it without reapplying it.
    files += (MOTION_FILE,)
    previous += (MOTION_FIXED,)
    expected += (MOTION_FIXED,)
    # The outer Pi overlay already owns both files. On Mac the inner overlay
    # applies and restores the same two hunks with the loader and PSO changes.
    if platform == "mac":
        alpha = Path(__file__).with_name("transparent.patch").read_bytes()
        check(hashlib.sha256(alpha).hexdigest() == ALPHA_PATCH, "alpha patch digest")
        patch += alpha
        clock = Path(__file__).with_name("mac-frame.patch").read_bytes()
        check(hashlib.sha256(clock).hexdigest() == MAC_FRAME_PATCH, "Mac frame timer digest")
        patch += clock
        files += (MAC_FRAME_FILE,)
        previous += (MAC_FRAME_FIXED if reverse else MAC_FRAME_BASE,)
        expected += (MAC_FRAME_BASE if reverse else MAC_FRAME_FIXED,)
    # All kits disable XR. Both FrameBetween users need the RD include,
    # even where transparent rendering belongs to a different overlay.
    files += ALPHA_FILES
    src = ALPHA_PI if key == "pi" else ALPHA_BASE
    dst = ALPHA_FIXED if platform in ("mac", "pi") else ALPHA_PLAIN
    previous += dst if reverse else src
    expected += src if reverse else dst
    files += COPY_FILES
    previous += COPY_BASE
    expected += COPY_BASE
    if reverse:
        previous = copy_digests(previous)
    else:
        expected = copy_digests(expected)
    copies = Path(__file__).with_name("screen-copy.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(copies).hexdigest() == COPY_PATCH, "screen copy digest")
    effects = Path(__file__).with_name("effect-provider.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(effects).hexdigest() == EFFECT_PATCH, "effect provider digest")
    shadow = Path(__file__).with_name("shadow-raster.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(shadow).hexdigest() == SHADOW_PATCH, "shadow raster digest")
    gather = Path(__file__).with_name("gather.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(gather).hexdigest() == GATHER_PATCH, "screen gather digest")
    deltas = (patch, copies, effects, shadow, gather)
    if platform == "mac":
        present = Path(__file__).with_name("present.patch").read_bytes().replace(b"\r\n", b"\n")
        check(hashlib.sha256(present).hexdigest() == PRESENT_PATCH, "Mac drawable digest")
        deltas += (present,)
        files += (PRESENT_FILE, CLUSTER_FILE) + COMPILER_FILES
        stages = (PRESENT_DRIVER, PRESENT_RD, PRESENT_HEADER)
        if reverse:
            previous = stages + previous[len(stages):] + (PRESENT_FIXED, CLUSTER_FIXED) + COMPILER_FIXED
            expected += (PRESENT_BASE, CLUSTER_BASE) + COMPILER_BASE
        else:
            previous += (PRESENT_BASE, CLUSTER_BASE) + COMPILER_BASE
            expected = stages + expected[len(stages):] + (PRESENT_FIXED, CLUSTER_FIXED) + COMPILER_FIXED
        if reverse:
            previous = tuple(SCREEN_DIGESTS.get(d, d) for d in previous)
        else:
            expected = tuple(SCREEN_DIGESTS.get(d, d) for d in expected)
    sgsr = Path(__file__).with_name("sgsr1.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(sgsr).hexdigest() == SGSR_PATCH, "SGSR patch digest")
    deltas += (sgsr,)
    files += SGSR_FILES
    if reverse:
        previous = tuple(SGSR_DIGESTS.get(d, d) for d in previous) + SGSR_FIXED
        expected += SGSR_BASE
    else:
        previous += SGSR_BASE
        expected = tuple(SGSR_DIGESTS.get(d, d) for d in expected) + SGSR_FIXED
    lean_taa = Path(__file__).with_name("lean-taa.patch").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(lean_taa).hexdigest() == LEAN_TAA_PATCH, "lean TAA patch digest")
    deltas += (lean_taa,)
    if reverse:
        previous = tuple(LEAN_TAA_DIGESTS.get(d, d) for d in previous)
    else:
        expected = tuple(LEAN_TAA_DIGESTS.get(d, d) for d in expected)
    root = Path.cwd()
    paths = [root / f for f in files]
    for path in paths:
        check(path.resolve() == path and path.is_file() and path.stat().st_nlink == 1, str(path))
    new_names = tuple(name for name, _ in SGSR_NEW)
    new_paths = [root / name for name in new_names]
    new_digests = tuple(digest for _, digest in SGSR_NEW)
    folders = [root / name for name in SGSR_DIRS]
    for path in new_paths:
        check(path.resolve() == path, str(path))
        if reverse:
            check(path.is_file() and path.stat().st_nlink == 1, str(path))
        else:
            check(not path.exists() and not path.is_symlink(), str(path) + " already exists")
            check(path.parent.is_dir() or path.parent in folders, str(path.parent))
    for folder in folders:
        check(folder.resolve() == folder and (folder.is_dir() or not folder.exists()), str(folder))
    original = [p.read_bytes() for p in paths]
    check(tuple(hashlib.sha256(b).hexdigest() for b in original) == previous, "modified source or wrong platform")
    added = [p.read_bytes() for p in new_paths] if reverse else []
    check(tuple(hashlib.sha256(b).hexdigest() for b in added) == (new_digests if reverse else ()), "modified SGSR source")
    with tempfile.TemporaryDirectory() as tmp:
        for name, data in zip(files + new_names, original + added):
            path = Path(tmp) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        cmd = ["git", "-c", "core.autocrlf=false", "apply", "--no-index", "--unidiff-zero"]
        for delta in (reversed(deltas) if reverse else deltas):
            subprocess.run(cmd + (["-R"] if reverse else []) + ["-"], input=delta, cwd=tmp, check=True,
                           env={**{k: v for k, v in os.environ.items() if not k.startswith("GIT_")},
                                "GIT_CEILING_DIRECTORIES": str(Path(tmp).parent)})
        updated = [(Path(tmp) / f).read_bytes() for f in files]
        if reverse:
            check(not any((Path(tmp) / f).exists() for f in new_names), "SGSR files left by restore")
            created = []
        else:
            created = [(Path(tmp) / f).read_bytes() for f in new_names]
    check(tuple(hashlib.sha256(b).hexdigest() for b in updated) == expected, "result digest")
    check(tuple(hashlib.sha256(b).hexdigest() for b in created) == (() if reverse else new_digests), "SGSR result digest")
    touched = []
    # SGSR folders and files this run added (apply) or took away (restore), for rollback.
    moved_dirs = []
    moved_files = []
    try:
        for path, old, new in zip(paths, original, updated):
            check(path.read_bytes() == old, "concurrent edit")
            touched.append((path, old, new))
            path.write_bytes(new)
        if reverse:
            for path, old in zip(new_paths, added):
                check(path.read_bytes() == old, "concurrent edit")
                moved_files.append((path, old))
                path.unlink()
            for folder in folders:
                if folder.is_dir() and not any(folder.iterdir()):
                    folder.rmdir()
                    moved_dirs.append(folder)
        else:
            for folder in folders:
                if not folder.exists():
                    folder.mkdir()
                    moved_dirs.append(folder)
            for path, new in zip(new_paths, created):
                with path.open("xb") as out:
                    moved_files.append((path, new))
                    out.write(new)
        check([p.read_bytes() for p in paths] == updated, "postcondition")
        if reverse:
            check(not any(p.exists() or p.is_symlink() for p in new_paths), "postcondition")
        else:
            check([p.read_bytes() for p in new_paths] == created, "postcondition")
    except BaseException:
        for path, old, new in touched:
            if path.read_bytes() == new:
                path.write_bytes(old)
        if reverse:
            for folder in moved_dirs:
                if not folder.exists():
                    folder.mkdir()
            for path, old in moved_files:
                if not path.exists():
                    path.write_bytes(old)
        else:
            # Each was created exclusively by this run, so remove it even if its write was cut short.
            for path, new in moved_files:
                if path.is_file() and not path.is_symlink():
                    path.unlink()
            for folder in moved_dirs:
                if folder.is_dir() and not any(folder.iterdir()):
                    folder.rmdir()
        raise
    if not reverse:
        print("mac" if platform == "mac" else key)


if __name__ == "__main__":
    change(*sys.argv[1:])
