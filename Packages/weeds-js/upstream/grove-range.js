// Expand an active level by the same fraction on either side of the cut.
export function overlap(row,levels,l,d){
  let first=l,end=l
  while(first>0&&d<=levels[first-1].upTo*1.12)first--
  while(end+1<levels.length&&d>=levels[end].upTo*.88)end++
  row.first=first
  row.end=end
}
