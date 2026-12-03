using System;

namespace GameEngine.Scripting
{
    public partial struct WeatherManager
    {
        /// <summary>Blend from the live weather to the requested condition. Zero seconds applies it on the next weather update.</summary>
        public void TransitionTo(WeatherCondition condition, float seconds)
        {
            if (!float.IsFinite(seconds) || seconds < 0)
                throw new ArgumentOutOfRangeException(nameof(seconds));
            Condition = condition;
            TransitionSeconds = seconds;
        }
    }
}
