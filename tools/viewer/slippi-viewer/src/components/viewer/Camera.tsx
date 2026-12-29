import { createEffect, createMemo, createSignal, ParentProps } from "solid-js";
import { Frame } from "~/common/types";
import { access } from "~/state/accessor";

export function Camera(props: ParentProps) {
  const [center, setCenter] = createSignal<[number, number] | undefined>();
  const [scale, setScale] = createSignal<number | undefined>();
  let previousFrames: Frame[] | undefined;
  let previousFrame: number | undefined;

  createEffect(() => {
    const followSpeeds = [0.04, 0.04];
    const padding = [25, 25];
    const minimums = [100, 100];

    const currentFrame: Frame = access("currentFrame");
    if (!currentFrame) return;
    const frames: Frame[] = access("frames");
    const frame: number = access("frame");
    const snap = frames !== previousFrames || previousFrame === undefined ||
      frame <= previousFrame || frame - previousFrame > Math.max(1, access("framesPerTick"));
    previousFrames = frames;
    previousFrame = frame;
    const focuses = currentFrame.players
      .filter((player) => player && player.state.stocksRemaining > 0 && !player.state.isDead)
      .map((player) => ({
        x: player.state.xPosition,
        y: player.state.yPosition,
      }));
    if (!focuses.length) return;
    const xs = focuses.map(({ x }) => x);
    const ys = focuses.map(({ y }) => y);
    const xMin = Math.min(...xs) - padding[0];
    const xMax = Math.max(...xs) + padding[0];
    const yMin = Math.min(...ys) - padding[1];
    const yMax = Math.max(...ys) + padding[1];
    const newCenterX = (xMin + xMax) / 2;
    const newCenterY = (yMin + yMax) / 2;
    const xRange = Math.max(xMax - xMin, minimums[0]);
    const yRange = Math.max(yMax - yMin, minimums[1]);
    // scale both axes based on the most zoomed out one.
    const scaling = Math.min(640 / xRange, 480 / yRange);

    setCenter((oldCenter) => [
      snap ? newCenterX : smooth(oldCenter?.[0] ?? newCenterX, newCenterX, followSpeeds[0]),
      snap ? newCenterY : smooth(oldCenter?.[1] ?? newCenterY, newCenterY, followSpeeds[1]),
    ]);
    setScale(
      (oldScaling) =>
        snap ? scaling : smooth(oldScaling ?? scaling, scaling, Math.max(...followSpeeds))
    );
  });
  const transforms = createMemo(() =>
    [
      `scale(${(scale() ?? 1) * access("zoom")})`,
      `translate(${(center()?.[0] ?? 0) * -1}, ${(center()?.[1] ?? 0) * -1})`,
    ].join(" ")
  );

  return <g transform={transforms()}>{props.children}</g>;
}

function smooth(from: number, to: number, byPercent: number): number {
  return from + (to - from) * byPercent;
}
