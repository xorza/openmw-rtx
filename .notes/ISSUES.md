# Open issues

- **A hidden texture planned coarser than it wants is counted as below its want**: `ResidencyPlan::run` counts every
  demanded tier into `PlanResult::mBelowWant`, a predicted band's hidden ground among them, and the tour's below-want
  finding reads the count as textures drawn coarser than they want.
