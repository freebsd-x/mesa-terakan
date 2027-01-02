/*
 * SPDX-License-Identifier: MIT
 */

#ifndef TERAKAN_VK_PIPELINE_CREATION_H
#define TERAKAN_VK_PIPELINE_CREATION_H

#include "util/os_time.h"
#include "vk_util.h"

#include <stdint.h>
#include <vulkan/vulkan_core.h>

/* Every pipeline is compiled, as there's no pipeline cache yet: an application that asks not to
 * compile never gets one.
 */
static inline bool
terakan_vk_pipeline_creation_must_not_compile(VkPipelineCreateFlags2KHR const create_flags)
{
   return (create_flags & VK_PIPELINE_CREATE_2_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT_KHR) != 0;
}

/* Errors are more important than that compilation is required. */
static inline VkResult
terakan_vk_pipeline_creation_combine_results(VkResult const previous, VkResult const current)
{
   return previous < VK_SUCCESS && current >= VK_SUCCESS ? previous : current;
}

/* VK_EXT_pipeline_creation_feedback. `create_info_next` is pNext of the pipeline creation
 * information. The stages aren't measured separately, so what is returned for them is not valid.
 */
static inline void
terakan_vk_pipeline_creation_write_feedback(void const * const create_info_next,
                                            int64_t const start_nanoseconds)
{
   VkPipelineCreationFeedbackCreateInfo const * const feedback =
      vk_find_struct_const(create_info_next, PIPELINE_CREATION_FEEDBACK_CREATE_INFO);
   if (feedback == NULL) {
      return;
   }
   *feedback->pPipelineCreationFeedback = (VkPipelineCreationFeedback){
      .flags = VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT,
      .duration = (uint64_t)(os_time_get_nano() - start_nanoseconds),
   };
   for (uint32_t stage_index = 0; stage_index < feedback->pipelineStageCreationFeedbackCount;
        ++stage_index) {
      feedback->pPipelineStageCreationFeedbacks[stage_index] = (VkPipelineCreationFeedback){};
   }
}

#endif /* TERAKAN_VK_PIPELINE_CREATION_H */
