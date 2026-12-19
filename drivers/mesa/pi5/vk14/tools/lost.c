/* Device loss must reach an app that only polls (vkGetFenceStatus) and its
 * next vkQueueSubmit, not only one that blocks in a wait. Submits a shader
 * that never ends; the v3d kernel resets the GPU for the hang (ONE deliberate
 * reset, logged in dmesg) and V3DV must then report VK_ERROR_DEVICE_LOST.
 *   lost ICD SPV_DIR     (VKT_GPU=1 submits the hang; without it, shim only)
 */
#include "vkt.h"
#include <time.h>

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   PFN_vkCreateFence CreateFence = (PFN_vkCreateFence)t.gipa(t.inst, "vkCreateFence");
   PFN_vkGetFenceStatus GetFenceStatus = (PFN_vkGetFenceStatus)t.gipa(t.inst, "vkGetFenceStatus");
   VKT_CHECK(CreateFence && GetFenceStatus, "no fence entrypoints");
   struct vkt_buf b = vkt_buffer(&t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(b.map, 0, 64);
   struct vkt_compute c = vkt_compute(&t, "lost.comp", &b, 1);
   checks++;
   if (!t.gpu)
      return vkt_done(&t, "lost", checks);

   VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
   VkFence fence; VKR(CreateFence(t.dev, &fci, NULL, &fence));
   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.l, 0, 1, &c.s, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   VKR(t.vkEndCommandBuffer(cb));
   VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
   VKR(t.vkQueueSubmit(t.q, 1, &si, fence));

   struct timespec t0, now; clock_gettime(CLOCK_MONOTONIC, &t0);
   VkResult r = VK_NOT_READY; double secs = 0;
   while (r == VK_NOT_READY && secs < 30) {
      struct timespec ms = { 0, 10 * 1000 * 1000 }; nanosleep(&ms, NULL);
      r = GetFenceStatus(t.dev, fence);
      clock_gettime(CLOCK_MONOTONIC, &now);
      secs = (now.tv_sec - t0.tv_sec) + (now.tv_nsec - t0.tv_nsec) / 1e9;
   }
   printf("LOST poll: vkGetFenceStatus %d after %.2f s\n", r, secs);
   checks++;
   VKT_CHECK(r == VK_ERROR_DEVICE_LOST, "fence poll returned %d, not DEVICE_LOST", r);

   VkCommandBuffer cb2 = vkt_begin(&t);
   VKR(t.vkEndCommandBuffer(cb2));
   si.pCommandBuffers = &cb2;
   VkResult r2 = t.vkQueueSubmit(t.q, 1, &si, VK_NULL_HANDLE);
   printf("LOST next submit: %d\n", r2);
   checks++;
   VKT_CHECK(r2 == VK_ERROR_DEVICE_LOST, "next submit returned %d, not DEVICE_LOST", r2);
   return vkt_done(&t, "lost", checks);
}
