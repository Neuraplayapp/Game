-- L16c/L10a flood listener: rising water fires Lua flood events in this box.
world.trigger{name='flood_zone', shape='box', min={-6, -2, -6}, max={6, 8, 6},
  on_flood=function(c)
    world.log(string.format('flood:%s@%s level=%.2f', c.object, c.name, c.y))
  end}
