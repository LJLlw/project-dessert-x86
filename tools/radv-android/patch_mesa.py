#!/usr/bin/env python3
"""patch_mesa.py -- change RADV, Mesa's driver for AMD graphics, for Android 17. Runs in Mesa's source folder, on unchanged files.

Video: SurfaceFlinger asks about buffers in the format YV12. RADV answers such questions itself and does not know that format; Mesa's shared
code does, and takes over when RADV's function is gone.

Protected memory: Android's allocator (minigbm) has none for AMD, so RADV must not offer any.

Two graphics queues: what draws apps and the desktop (Skia on Vulkan) wants two queues that can do graphics and aborts with RADV's one. The
hardware has one graphics ring for each amdgpu context. So the second queue gets a context of its own, and both use ring 0 of theirs; there is
no ring 1, and using it loses the device (seen by fukayatti/gbos-x86-port). A text in the driver tells hook.sh that it has the two queues;
with an older driver the desktop stays on OpenGL.

Vulkan version: with android-strict (Mesa's default for Android) RADV says 1.1, and Google's camera HAL needs 1.2. It is now what it is on Linux.

The queues and the version are ideas of alesimula/project-churro and fukayatti/gbos-x86-port, who run both on Ryzen laptops.
"""
from mesa_edit import change, function

RADV = 'src/amd/vulkan/'

function(RADV + 'radv_android.c', 'radv_GetAndroidHardwareBufferPropertiesANDROID')

change(RADV + 'radv_physical_device.c',
       ('radv_supports_tmz = pdev->info.gfx_level >= GFX10 || pdev->info.family == CHIP_VEGA10;',
        'radv_supports_tmz = false; /* DESSERT: Android has no protected memory for AMD */'),
       # the graphics family is the only one with these flags
       ('''.queueFlags = gfx_flags | radv_queue_family_protected_flag(pdev, RADV_QUEUE_GENERAL),
            .queueCount = 1,''', '''.queueFlags = gfx_flags | radv_queue_family_protected_flag(pdev, RADV_QUEUE_GENERAL),
            .queueCount = 2, /* DESSERT: for Skia on Vulkan */'''),
       ('#include "radv_physical_device.h"\n', '''#include "radv_physical_device.h"

/* DESSERT: hook.sh looks for this text */
const char dessert_radv_marker[] __attribute__((used, retain)) = "DESSERT_RADV_GFX_QUEUES=2";
'''),
       ('#ifdef ANDROID_STRICT\n      .apiVersion', '#if 0 /* DESSERT: 1.3 for cards before GFX8, as on Linux */\n      .apiVersion'))

# Which ring a queue uses, and whether it has a context that has to be destroyed with it.
RING_OF = 'enum amd_ip_type radv_queue_ring(const struct radv_queue *queue);\n'
change(RADV + 'radv_queue.h', (RING_OF, RING_OF + '''
/* DESSERT: the graphics queues have a context each and use its only ring */
static inline int
radv_queue_ring_index(const struct radv_queue *queue)
{
   return queue->state.qf == RADV_QUEUE_GENERAL ? 0 : queue->vk.index_in_family;
}
'''))

RING = '.queue_index = queue->vk.index_in_family,', '.queue_index = radv_queue_ring_index(queue),'
WAIT = 'ring, queue->vk.index_in_family)', 'ring, radv_queue_ring_index(queue))'
change(RADV + 'tools/radv_debug_hang.c', (*WAIT, 2))
change(RADV + 'radv_queue.c', (*RING, 3),
       ('''   VkResult result = vk_queue_init(&queue->vk, &device->vk, create_info, idx);
   if (result != VK_SUCCESS)
      return result;
''', '''   /* DESSERT: a second graphics queue does not share the device's context */
   const bool own_ctx = queue->state.qf == RADV_QUEUE_GENERAL && idx > 0;
   VkResult result;
   if (own_ctx) {
      result = device->ws->ctx_create(device->ws, queue->priority, &queue->hw_ctx);
      if (result != VK_SUCCESS)
         return result;
   }

   result = vk_queue_init(&queue->vk, &device->vk, create_info, idx);
   if (result != VK_SUCCESS) {
      if (own_ctx)
         device->ws->ctx_destroy(queue->hw_ctx);
      return result;
   }
'''),
       ('''fail:
   vk_queue_finish(&queue->vk);
''', '''fail:
   vk_queue_finish(&queue->vk);
   if (own_ctx)
      device->ws->ctx_destroy(queue->hw_ctx);
'''),
       ('''   radv_queue_state_finish(&queue->state, device);
   vk_queue_finish(&queue->vk);
''', '''   radv_queue_state_finish(&queue->state, device);
   vk_queue_finish(&queue->vk);
   if (queue->state.qf == RADV_QUEUE_GENERAL && queue->vk.index_in_family > 0)
      device->ws->ctx_destroy(queue->hw_ctx); /* DESSERT: its own, see radv_queue_init */
'''))

# the version for Android goes, the one for Linux stays
change(RADV + 'radv_instance.h', ('#ifdef ANDROID_STRICT\n#define RADV_API_VERSION ', '#if 0 /* DESSERT */\n#define RADV_API_VERSION '))
