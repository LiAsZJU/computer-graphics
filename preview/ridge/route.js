import {Vector3,Quaternion,Matrix4} from 'three';

// Fixed world coordinates from a full-throttle test flight, in metres.
// No aircraft inputs or time targets are stored in the route.
export const origin=new Vector3(9390,1790,-15400);
export const initialHeading=182*Math.PI/180;
const sections=[
  ['河谷起跑',
    [9361,1790,-14565,145],
    [9431,1790,-13684,120],
    [9321,1790,-12795,98],
    [9244,1790,-11863,116,'knife'],
    [9211,1790,-11127,112,'invert'],
    [9178,1790,-10390,109,'knife'],
    [9144,1790,-9621,122,'flat'],
  ],
  ['林间右弯',
    [8962,1790,-8917,144],
    [8678,1790,-8237,116],
    [8356,1790,-7464,89],
    [8162,1793,-7001,110],
    [7806,2037,-6148,123],
    [7369,2224,-5630,145],
    [6764,2410,-5278,125],
    [6019,2638,-4846,111,'roll'],
    [5137,2909,-4333,115],
  ],
  ['雪脊爬升',
    [4336,2930,-3866,128],
    [3641,2929,-3461,99,'knife'],
    [2953,2928,-2864,138],
    [2803,2930,-2283,118],
    [2604,3094,-1499,106],
    [2335,3352,-439,92],
    [2060,3397,653,118,'flat'],
  ],
  ['峰南横切',
    [1796,3398,1142,123],
    [1274,3396,1329,90],
    [380,3392,1459,110],
    [-781,3388,1628,104,'roll'],
    [-1424,3386,1865,133],
    [-1696,3387,2497,141],
    [-1983,3391,3564,124,'invert'],
    [-2278,3394,4663,126,'flat'],
  ],
  ['冰川俯冲',
    [-2506,3202,5518,122],
    [-2803,2898,6630,95],
    [-3054,2857,7565,135],
    [-3323,2860,8568,113,'roll'],
    [-3488,2862,9182,140],
  ],
  ['向下折返',
    [-3680,2864,9894,135,'invert'],
    [-3745,2809,10138,111],
    [-3778,2651,10262,100],
    [-3782,2443,10275,100],
    [-3753,2265,10169,100],
    [-3695,2183,9953,109],
    [-3481,2176,9153,117,'flat'],
    [-3272,2170,8376,91],
    [-3133,2165,7858,113],
  ],
  ['谷底反跃',
    [-2929,2288,7100,116],
    [-2718,2443,6315,110],
    [-2572,2456,5771,94],
    [-2420,2451,5205,119],
    [-2357,2518,4971,112],
    [-2328,2676,4862,100],
    [-2328,2867,4862,100],
    [-2356,3019,4967,100],
    [-2409,3083,5162,120,'invert'],
  ],
  ['终点俯冲',
    [-2647,3095,6050,121,'flat'],
    [-2864,3106,6858,92],
    [-3074,2885,7639,99],
    [-3318,2580,8548,94],
    [-3520,2327,9300,110],
    [-3736,2295,10104,83,'finish'],
  ],
];

export const gates=sections.flatMap(([name,...rows],section)=>rows.map(([x,y,z,radius,kind='open'])=>
  ({section,name,center:new Vector3(x,y,z),radius,kind})));
const vertical=new Vector3(0,1,0);
let previous=origin;
for(const [i,g] of gates.entries()){
  const incoming=g.center.clone().sub(previous);
  g.distance=incoming.length();
  incoming.normalize();
  const next=gates[i+1];
  const outgoing=next?next.center.clone().sub(g.center).normalize():incoming;
  g.normal=incoming.clone().add(outgoing).normalize();
  g.bend=outgoing.clone().sub(incoming);
  g.frame=new Quaternion().setFromRotationMatrix(new Matrix4().lookAt(new Vector3(),g.normal,vertical));
  previous=g.center;
}
export const lengthMetres=gates.reduce((sum,g)=>sum+g.distance,0);
