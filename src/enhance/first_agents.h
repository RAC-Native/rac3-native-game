// First Agents (docs/first_agents.md). At level load, fit the cut robot to the
// released weapon's animation, attachment and sound slots. No save changes.
#ifndef RAC3_ENHANCE_FIRST_AGENTS_H
#define RAC3_ENHANCE_FIRST_AGENTS_H

namespace rac3::enhance {

// With the option off neither load callback reads or writes game memory.
void first_agents_install();

}  // namespace rac3::enhance

#endif
