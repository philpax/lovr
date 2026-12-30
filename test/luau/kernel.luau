--!strict
-- A hot function that is left for tiered compilation to find.
local kernel = {}

function kernel.integrate(steps: number): number
  local sum = 0
  local position = vector.create(0, 0, 0)
  for i = 1, steps do
    local x = i * 0.5
    sum += (x * x - x) / (x + 1)
    position += vector.create(1, 2, 3) * 0.001
  end
  return sum + position.x + position.y + position.z
end

return kernel
