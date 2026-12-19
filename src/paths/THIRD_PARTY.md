# Third parties

No code here is anyone else's, so no licence of theirs applies. The methods, from publications:

- The coarse map (`coarse.rs`): Botea, Müller, Schaeffer, "Near Optimal Hierarchical Path-Finding", Journal of Game Development, 2004.
  Differences: ends and some middles of each opening as gates, blocks made when needed, distances as the crow flies, A* that leans
  towards the goal by a tenth (weighted A*: Pohl, 1970).
- Searching, then pulling the way straight: as Recast and Detour do (github.com/recastnavigation/recastnavigation, zlib). Only
  measured against, by the studio's comparison; not built in.
- Considered: Polyanya (github.com/vleue/polyanya, MIT or Apache 2.0), exact ways over a mesh. It needs a mesh made again at each change.
