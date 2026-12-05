// Shared state between ANet Card hardware drivers. Not part of the public API.
#pragma once

class HiYaKaPca9557;

namespace hw::internal {

// The PCA9557 expander drives LCD CS/DC/RST/backlight and the motor.
HiYaKaPca9557* Expander();

}  // namespace hw::internal
